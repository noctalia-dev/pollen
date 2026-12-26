#include "config/config_service.h"
#include "core/deferred_call.h"
#include "dbus/logind/logind_service.h"
#include "i18n/i18n_service.h"
#include "ipc/ipc_service.h"
#include "launcher/session_provider.h"
#include "shell/session/session_ipc.h"
#include "shell/session/session_lock_coordinator.h"
#include "test_check.h"
#include "umbriel/desktop_state.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace {
  using nlohmann::json;
  using Failure = SessionLockCoordinator::Failure;
  using namespace std::chrono_literals;
  std::atomic<int> elapsed{0};

  void sendFrame(int fd, const std::string& frame) {
    TEST_CHECK(send(fd, frame.data(), frame.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(frame.size()));
  }

  int acceptCommand(int listener, std::string_view name) {
    pollfd pending{listener, POLLIN, 0};
    TEST_CHECK(poll(&pending, 1, 1500) == 1);
    const int fd = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
    TEST_CHECK(fd >= 0);
    std::string line;
    char c;
    while (read(fd, &c, 1) == 1 && c != '\n') {
      line.push_back(c);
    }
    TEST_CHECK(json::parse(line).at("cmd") == name);
    return fd;
  }

  void deferred() {
    DeferredCall::drainWakeFd();
    for (auto& fn : DeferredCall::takePending()) {
      fn();
    }
  }

  void waitForExit() {
    pollfd wake{DeferredCall::wakeFd(), POLLIN, 0};
    TEST_CHECK(poll(&wake, 1, 3000) == 1);
    deferred();
  }
} // namespace

extern "C" int __real_clock_gettime(clockid_t, timespec*);
extern "C" int __wrap_clock_gettime(clockid_t clock, timespec* value) {
  const int result = __real_clock_gettime(clock, value);
  if (clock == CLOCK_BOOTTIME && result == 0) {
    value->tv_sec += elapsed.load();
  }
  return result;
}

void checkSessionLock(
    LogindService& service, std::function<void(bool)>& onSleep, const std::function<void(bool)>& prepare,
    std::atomic<int>& hint, std::atomic<bool>& deny
) {
  i18n::Service::instance().init("en");
  ConfigService config;
  const auto actions = json::array({{{"action", "suspend"}}});
  TEST_CHECK(config.applyOverridesJson({{"shell.session.actions", actions}}, json(), false));
  const auto path = pollen::umbriel::ipc::socketPath();
  sockaddr_un addr{.sun_family = AF_UNIX};
  TEST_CHECK(!path.empty() && path.size() < sizeof(addr.sun_path));
  std::memcpy(addr.sun_path, path.data(), path.size());
  const auto listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  TEST_CHECK(listener >= 0 && bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
  TEST_CHECK(listen(listener, 4) == 0);
  const std::filesystem::path marker = path + ".marker";
  const std::string command = "printf s >> " + marker.string();
  std::ofstream(marker).close();
  auto count = [&] { return std::filesystem::file_size(marker); };
  WaylandConnection wayland;
  umbriel::DesktopState platform(wayland);
  SessionActionRunner runner(platform);
  runner.setPowerConfig({.suspend = command});
  std::vector<bool> transitions;
  std::vector<Failure> errors;
  int releases = 0;
  SessionLockCoordinator locks(
      runner, &service,
      {
          .setLocked =
              [&](bool locked, bool edge) {
                if (edge) {
                  transitions.push_back(locked);
                }
              },
          .releaseFade = [&] { ++releases; },
          .report = [&](Failure error) { errors.push_back(error); },
      }
  );
  runner.setHooks({.onRequest = [&](SessionRequest request) { return locks.request(request); }});
  onSleep = [&](bool sleeping) { locks.prepareForSleep(sleeping); };
  SessionProvider launcher(&config, &runner);
  IpcService ipc;
  registerSessionIpc(ipc, runner, config);
  int peer = acceptCommand(listener, "subscribe");
  auto dispatch = [&] {
    std::vector<pollfd> fds;
    locks.addPollFds(fds);
    TEST_CHECK(fds.size() == 1 && poll(fds.data(), fds.size(), 1000) == 1);
    locks.dispatch(fds, 0);
    deferred();
  };
  auto state = [](int id, std::string_view status, std::string_view owner = "desktop") {
    return json{{"id", id}, {"state", status}, {"logind", owner}};
  };
  auto event = [](const json& data) { return json{{"event", "session_lock"}, {"data", data}}.dump() + '\n'; };
  auto publish = [&](const json& data) {
    sendFrame(peer, event(data));
    dispatch();
  };
  auto reply = [&](const json& data, auto run) {
    std::jthread worker([&] {
      int fd = acceptCommand(listener, "lock");
      sendFrame(fd, data.dump() + '\n');
      close(fd);
    });
    run();
  };
  auto pending = [&](int id, auto run) { reply({{"ok", state(id, "pending")}}, run); };
  auto suspend = [&] { return ipc.dispatch({{"cmd", "session-suspend"}}); };
  auto launch = [&] {
    const auto results = launcher.query("");
    TEST_CHECK(results.size() == 1 && launcher.activate(results.front()));
  };
  auto expectFailure = [&](Failure error) {
    TEST_CHECK(errors == std::vector{error});
    errors.clear();
  };

  publish(state(0, "unlocked"));
  TEST_CHECK(service.hasSleepDelayInhibit() && hint == 0 && transitions.empty());
  // Menu, IPC and launcher join one in-flight lock. Pending is not a hint, hook or launch.
  pending(1, [&] { runner.invoke({.action = "suspend"}); });
  TEST_CHECK(suspend());
  launch();
  publish(state(1, "pending"));
  TEST_CHECK(count() == 0 && releases == 0 && hint == 0 && transitions.empty());
  publish(state(1, "locked"));
  waitForExit();
  TEST_CHECK(count() == 1 && releases == 1 && hint == 1 && transitions == std::vector{true});
  publish(state(1, "locked"));
  publish(state(1, "pending"));
  publish(state(1, "unlocked"));
  publish(state(1, "locked"));
  TEST_CHECK(hint == 0 && transitions == std::vector<bool>{true, false});

  // No confirmation in a legacy reply, a rejected launch or a malformed frame.
  for (const json& invalid :
       {json{{"ok", nullptr}}, json{{"err", "unavailable"}}, json{{"ok", state(0, "locked")}},
        json{{"ok", state(-1, "locked")}}, json{{"ok", state(2, "locked", "other")}},
        json{{"ok", state(2, "started")}}}) {
    reply(invalid, [&] { TEST_CHECK(!suspend()); });
    expectFailure(Failure::LockAndSuspend);
  }
  pending(2, [&] { TEST_CHECK(runner.lock()); });
  TEST_CHECK(runner.lockThenSuspendDetached());
  sendFrame(peer, event(state(2, "locked")) + event(state(2, "unlocked")));
  dispatch();
  expectFailure(Failure::LockAndSuspend);
  pending(3, [&] { TEST_CHECK(suspend()); });
  elapsed += 6;
  publish(state(3, "locked"));
  expectFailure(Failure::LockAndSuspend);
  TEST_CHECK(count() == 1);
  reply({{"ok", state(3, "locked")}}, [&] { TEST_CHECK(suspend()); });
  deferred();
  waitForExit();
  TEST_CHECK(count() == 2);
  publish(state(3, "unlocked"));

  // Explicit Lock & Suspend and the default idle suspend still wait when the menu setting is off.
  locks.syncPolicy(false);
  TEST_CHECK(!service.hasSleepDelayInhibit());
  pending(4, [&] { runner.invoke({.action = "lock_and_suspend"}); });
  publish(state(4, "unlocked"));
  expectFailure(Failure::LockAndSuspend);
  TEST_CHECK(count() == 2);
  runner.invoke({.action = "suspend"});
  waitForExit();
  launch();
  waitForExit();
  TEST_CHECK(suspend());
  waitForExit();
  TEST_CHECK(locks.request(SessionRequest::SuspendUnlocked));
  waitForExit();
  TEST_CHECK(count() == 6);
  prepare(true);
  prepare(false);
  TEST_CHECK(errors.empty() && !service.hasSleepDelayInhibit());

  locks.syncPolicy(true);
  pending(5, [&] { prepare(true); });
  locks.prepareForSleep(true);
  TEST_CHECK(service.hasSleepDelayInhibit());
  publish(state(5, "locked"));
  TEST_CHECK(!service.hasSleepDelayInhibit());
  prepare(false);
  locks.prepareForSleep(false);
  TEST_CHECK(service.hasSleepDelayInhibit() && errors.empty());
  reply({{"ok", state(5, "locked")}}, [&] { prepare(true); });
  deferred();
  TEST_CHECK(!service.hasSleepDelayInhibit());
  prepare(false);
  publish(state(5, "unlocked"));
  TEST_CHECK(errors.empty() && count() == 6);

  // A wake with no confirmation warns once, even if the compositor reports locked afterwards.
  pending(6, [&] { TEST_CHECK(suspend()); });
  prepare(true);
  prepare(false);
  locks.prepareForSleep(false);
  publish(state(6, "locked"));
  expectFailure(Failure::Wake);
  publish(state(6, "unlocked"));
  pending(7, [&] { prepare(true); });
  locks.syncPolicy(false);
  TEST_CHECK(service.hasSleepDelayInhibit());
  elapsed += 3;
  publish(state(7, "locked"));
  TEST_CHECK(!service.hasSleepDelayInhibit() && errors.empty());
  prepare(false);
  expectFailure(Failure::Wake);
  TEST_CHECK(!service.hasSleepDelayInhibit() && count() == 6);
  publish(state(7, "unlocked"));
  deny = true;
  locks.syncPolicy(true);
  TEST_CHECK(!service.hasSleepDelayInhibit());
  reply({{"err", "no greeter"}}, [&] { prepare(true); });
  TEST_CHECK(errors.empty());
  deny = false;
  prepare(false);
  expectFailure(Failure::Wake);

  // The per-idle-rule bypass is consumed once, expires, and is revoked on command failure.
  TEST_CHECK(locks.request(SessionRequest::SuspendUnlocked));
  waitForExit();
  prepare(true);
  TEST_CHECK(!service.hasSleepDelayInhibit());
  prepare(false);
  TEST_CHECK(count() == 7 && errors.empty());
  TEST_CHECK(locks.request(SessionRequest::SuspendUnlocked));
  waitForExit();
  elapsed += 6;
  pending(8, [&] { prepare(true); });
  TEST_CHECK(service.hasSleepDelayInhibit());
  publish(state(8, "unlocked"));
  prepare(false);
  expectFailure(Failure::Wake);
  runner.setPowerConfig({.suspend = "exit 2"});
  TEST_CHECK(locks.request(SessionRequest::SuspendUnlocked));
  waitForExit();
  expectFailure(Failure::Suspend);
  pending(9, [&] { prepare(true); });
  publish(state(9, "locked"));
  prepare(false);
  publish(state(9, "unlocked"));
  TEST_CHECK(count() == 8 && errors.empty());

  runner.setPowerConfig({.suspend = command});
  pending(10, [&] { TEST_CHECK(suspend()); });
  publish(state(11, "pending"));
  expectFailure(Failure::LockAndSuspend);
  pending(11, [&] { TEST_CHECK(suspend()); });
  close(peer);
  dispatch();
  expectFailure(Failure::LockAndSuspend);
  TEST_CHECK(service.hasSleepDelayInhibit());
  const int timeout = locks.pollTimeoutMs();
  TEST_CHECK(timeout >= 0 && poll(nullptr, 0, timeout) == 0);
  locks.dispatch({}, 0);
  peer = acceptCommand(listener, "subscribe");
  const auto before = transitions.size();
  publish(state(11, "locked", "umbriel"));
  TEST_CHECK(transitions.size() == before + 1 && transitions.back() && hint == 0);
  TEST_CHECK(count() == 8 && errors.empty());
  close(peer);
  close(listener);
}
