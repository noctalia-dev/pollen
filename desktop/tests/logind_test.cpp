#include "app/shell_identity.h"
#include "dbus/logind/logind_service.h"
#include "dbus/system_bus.h"
#include "test_check.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <gio/gio.h>
#include <poll.h>
#include <thread>
#include <unistd.h>

void checkSessionLock(
    LogindService& service, std::function<void(bool)>& onSleep, const std::function<void(bool)>& prepare,
    std::atomic<int>& hint, std::atomic<bool>& deny
);

namespace {
  using namespace std::chrono_literals;
  const sdbus::ServiceName kLogin{"org.freedesktop.login1"};
  constexpr auto kManager = "org.freedesktop.login1.Manager";
  constexpr auto kSession = "org.freedesktop.login1.Session";

  void testLogind(const char* address, bool sessionTest) {
    TEST_CHECK(address && *address && g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, true));
    TEST_CHECK(g_setenv("XDG_SESSION_ID", "fixture", true));
    auto server = sdbus::createSessionBusConnectionWithAddress(address);
    server->requestName(kLogin);
    SystemBus bus;
    TEST_CHECK(bus.isNameOwner(kLogin, server->getUniqueName()));

    const sdbus::ObjectPath path{"/org/freedesktop/login1/session/fixture"};
    std::atomic<int> hint{-1}, reader{-1};
    std::atomic<std::uint64_t> limit{2'300'999};
    std::atomic<bool> deny{false};
    auto manager = sdbus::createObject(*server, sdbus::ObjectPath{"/org/freedesktop/login1"});
    manager
        ->addVTable(
            sdbus::registerMethod("GetSession").implementedAs([&](const std::string& id) {
              TEST_CHECK(id == "fixture");
              return sdbus::ObjectPath{path};
            }),
            sdbus::registerProperty("InhibitDelayMaxUSec").withGetter([&] {
              if (limit == 0) {
                throw sdbus::Error(sdbus::Error::Name{"org.freedesktop.DBus.Error.UnknownProperty"}, "No limit");
              }
              return limit.load();
            }),
            sdbus::registerMethod("Inhibit").implementedAs([&](const std::string& what, const std::string&,
                                                               const std::string&, const std::string& mode) {
              TEST_CHECK(what == "sleep" && mode == "delay");
              if (deny) {
                throw sdbus::Error(sdbus::Error::Name{"org.freedesktop.DBus.Error.AccessDenied"}, "Not allowed");
              }
              int pipe[2];
              TEST_CHECK(::pipe2(pipe, O_CLOEXEC) == 0);
              if (const int old = reader.exchange(pipe[0]); old >= 0) {
                pollfd event{old, POLLIN, 0};
                TEST_CHECK(::poll(&event, 1, 1000) == 1 && (event.revents & POLLHUP));
                close(old);
              }
              return sdbus::UnixFd{pipe[1], sdbus::adopt_fd};
            })
        )
        .forInterface(kManager);
    auto session = sdbus::createObject(*server, path);
    session->addVTable(
               sdbus::registerMethod("SetLockedHint").implementedAs([&](bool value) { hint = value; })
    ).forInterface(kSession);
    server->enterEventLoopAsync();

    LogindService service(bus);
    int locks = 0, edges = 0;
    bool sleeping = false;
    service.setLockCallback([&] { ++locks; });
    std::function<void(bool)> onSleep;
    service.setPrepareForSleepCallback([&](bool value) {
      ++edges;
      sleeping = value;
      if (onSleep) {
        onSleep(value);
      }
    });
    auto prepare = [&](bool value) {
      const auto previous = edges;
      manager->emitSignal("PrepareForSleep").onInterface(kManager).withArguments(value);
      const auto deadline = std::chrono::steady_clock::now() + 2s;
      while (edges == previous) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        bus.processPendingEvents();
        std::this_thread::sleep_for(1ms);
      }
      TEST_CHECK(edges == previous + 1 && sleeping == value);
    };
    auto checkReleased = [&] {
      sdbus::UnixFd fd{reader.exchange(-1), sdbus::adopt_fd};
      TEST_CHECK(fd.isValid() && !service.hasSleepDelayInhibit());
      pollfd event{fd.get(), POLLIN, 0};
      TEST_CHECK(::poll(&event, 1, 1000) == 1 && (event.revents & POLLHUP));
    };

    if (sessionTest) {
      checkSessionLock(service, onSleep, prepare, hint, deny);
      service.setLockBeforeSuspendEnabled(false);
      checkReleased();
      server->leaveEventLoop();
      return;
    }
    service.setLockBeforeSuspendEnabled(true);
    service.setSessionLockedHint(true);
    TEST_CHECK(reader == -1 && hint == -1);
    service.setSessionLockIntegrationEnabled(true);
    service.setSessionLockedHint(true);
    TEST_CHECK(hint == 1);
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(service.hasSleepDelayInhibit() && service.sleepDelayBudget() == 2200ms);
    limit = 20'000'000;
    session->emitSignal("Lock").onInterface(kSession);
    session->emitSignal("Unlock").onInterface(kSession);
    prepare(true);
    TEST_CHECK(locks == 1 && hint == 1 && service.sleepDelayBudget() == 2200ms);

    // A reload must not drop the pending delay or acquire another one after confirmation.
    service.setLockBeforeSuspendEnabled(false);
    pollfd event{reader.load(), POLLIN, 0};
    TEST_CHECK(service.hasSleepDelayInhibit() && event.fd >= 0 && ::poll(&event, 1, 0) == 0);
    service.releaseSleepDelayInhibit();
    checkReleased();
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(reader == -1 && !service.hasSleepDelayInhibit());
    prepare(false);
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(service.sleepDelayBudget() == 5s);
    service.setSessionLockedHint(false);
    TEST_CHECK(hint == 0);
    service.setLockBeforeSuspendEnabled(false);
    checkReleased();

    limit = 90'000;
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(service.sleepDelayBudget() == 0ms);
    service.releaseSleepDelayInhibit();
    checkReleased();
    limit = 0;
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(service.sleepDelayBudget() == 4s);
    service.releaseSleepDelayInhibit();
    checkReleased();
    deny = true;
    service.setLockBeforeSuspendEnabled(true);
    TEST_CHECK(!service.hasSleepDelayInhibit());
    prepare(true);
    prepare(false);

    // Queue both signals while login1 still owns its name, then replace it before dispatch.
    server->leaveEventLoop();
    session->emitSignal("Lock").onInterface(kSession);
    manager->emitSignal("PrepareForSleep").onInterface(kManager).withArguments(true);
    server->releaseName(kLogin);
    auto replacement = sdbus::createSessionBusConnectionWithAddress(address);
    replacement->requestName(kLogin);
    TEST_CHECK(bus.isNameOwner(kLogin, replacement->getUniqueName()));
    do {
      bus.processPendingEvents();
    } while (bus.hasPendingEvents());
    TEST_CHECK(locks == 1 && edges == 4 && !sleeping);
  }
} // namespace

int main(int argc, char**) {
  char dir[] = "/tmp/pollen-lock-XXXXXX";
  TEST_CHECK(mkdtemp(dir));
  for (const auto* key :
       {"HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "XDG_STATE_HOME", "XDG_DATA_HOME",
        "XDG_CONFIG_DIRS"}) {
    TEST_CHECK(setenv(key, dir, 1) == 0);
  }
  TEST_CHECK(setenv("UMBRIEL_SOCKET", (std::string(dir) + "/ipc").c_str(), 1) == 0);
  TEST_CHECK(setenv("GSETTINGS_BACKEND", "memory", 1) == 0);
  setApplicationIdentity(shellApplicationIdentity());
  auto* broker = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(broker);
  testLogind(g_test_dbus_get_bus_address(broker), argc == 2);
  g_test_dbus_down(broker);
  g_object_unref(broker);
  std::filesystem::remove_all(dir);
}
