#include "app/config_sync.h"
#include "app/navigation.h"
#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "mock_desktop_server.h"
#include "platform/service_state.h"
#include "schemas.h"

#include <chrono>
#include <glib.h>
#include <semaphore>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

using namespace pollen;
using namespace std::chrono_literals;

namespace {
  // Runs the replies of background reads, as the main loop does.
  bool waitFor(const bool& done, std::chrono::milliseconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!done && std::chrono::steady_clock::now() < end) {
      pollfd fd{DeferredCall::wakeFd(), POLLIN, 0};
      ::poll(&fd, 1, 10);
      DeferredCall::drainWakeFd();
      for (auto& task : DeferredCall::takePending()) {
        task();
      }
    }
    return done;
  }

  // A read that started before a write must not bring the old state back.
  void serviceState() {
    static std::atomic<int> value{1};
    static std::binary_semaphore started{0};
    static std::counting_semaphore<2> answer{0};
    bool ready = false;
    int replies = 0;
    ServiceState<int> state(
        [] {
          const int seen = value;
          started.release();
          answer.acquire();
          return seen;
        },
        [&] {
          ready = true;
          ++replies;
        }
    );
    state.refresh();
    started.acquire();
    value = 2;
    state.reread();
    state.refresh();
    answer.release(2);
    TEST_CHECK(!state.latest() && waitFor(ready, 2s));
    TEST_CHECK(state.latest() == 2 && replies == 1);
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadSchemas();
  serviceState();
  MockDesktopServer server;
  TEST_CHECK(g_setenv("XDG_CACHE_HOME", "/custom/cache", true));
  // Never reach the user's own session.
  TEST_CHECK(g_setenv("POLLEN_DESKTOP_SOCKET", server.socketPath.c_str(), true));
  TEST_CHECK(g_setenv("UMBRIEL_SOCKET", (server.dir / "missing").c_str(), true));

  Model model;
  Navigation navigation;
  bool ready = false;
  ConfigSync sync({
      .model = model,
      .navigation = navigation,
      .canRefresh = [] { return true; },
      .refreshReady = [&] { ready = true; },
      .paletteChanged = [] {},
      .edited = [] {},
      .desktopSaved = [] {},
      .failed = [] {},
      .rebuild = [] {},
      .applyEffects = [](std::uint16_t) {},
  });
  const auto snapshotReady = [&](std::chrono::milliseconds limit) {
    ready = false;
    return waitFor(ready, limit);
  };
  const auto& mode = setting("theme.mode");
  const auto edit = [&](const char* value) {
    TEST_CHECK(model.set(mode, std::string(value)));
    sync.commit(mode);
  };

  server.rejectTemplates = true;
  sync.start();
  TEST_CHECK(sync.canEditDesktop() && sync.umbrielFailed() && model.builtinTemplates.empty());

  // An Umbriel from before these commands needs an update, not a look at the log.
  const auto umbrielProblem = [&] { return sync.problems().front(); };
  TEST_CHECK(
      umbrielProblem().message
      == i18n::tr("settings.window.load-failed", "path", "/custom/cache/pollen-settings/pollen-settings.log")
  );
  {
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address{.sun_family = AF_UNIX};
    g_strlcpy(address.sun_path, (server.dir / "missing").c_str(), sizeof(address.sun_path));
    TEST_CHECK(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && listen(listener, 1) == 0);
    std::jthread old([listener] {
      const int client = accept(listener, nullptr, nullptr);
      char request[256];
      TEST_CHECK(read(client, request, sizeof(request)) > 0);
      constexpr std::string_view reply = "{\"err\":\"unknown command: config-dump\"}\n";
      TEST_CHECK(send(client, reply.data(), reply.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(reply.size()));
      close(client);
    });
    umbrielProblem().retry();
    old.join();
    close(listener);
    unlink(address.sun_path);
  }
  TEST_CHECK(umbrielProblem().message == i18n::tr("settings.window.umbriel-outdated"));
  umbrielProblem().retry();
  TEST_CHECK(
      umbrielProblem().message
      == i18n::tr("settings.window.load-failed", "path", "/custom/cache/pollen-settings/pollen-settings.log")
  );

  // A snapshot read before a save is older than the saved value.
  sync.refresh();
  TEST_CHECK(snapshotReady(2s));
  edit("Light");
  sync.applyRefresh();
  TEST_CHECK(!sync.desktopFailed() && model.get(mode) == Value{"Light"});
  TEST_CHECK(server.overrides["theme"]["mode"] == "light");
  sync.refresh();
  TEST_CHECK(snapshotReady(2s));
  sync.applyRefresh();
  TEST_CHECK(model.get(mode) == Value{"Light"});

  // A failed save keeps the edit and its Retry button, whatever else changes meanwhile.
  server.rejectWrites = true;
  edit("Dark");
  TEST_CHECK(sync.desktopFailed() && !sync.canEditDesktop());
  server.overrides["shell"]["font"]["size"] = 13.5;
  sync.desktopChanged();
  TEST_CHECK(!snapshotReady(200ms));
  sync.applyRefresh();
  TEST_CHECK(sync.desktopFailed() && model.get(mode) == Value{"Dark"});
  server.rejectWrites = false;
  sync.problems().front().retry();
  TEST_CHECK(!sync.desktopFailed() && server.overrides["theme"]["mode"] == "dark");

  server.rejectWrites = true;
  edit("Light");
  sync.problems().front().discard();
  TEST_CHECK(!sync.desktopFailed() && model.get(mode) == Value{"Dark"});
  TEST_CHECK(model.get("shell.font.size") == Value{135});

  // App theming asks again for the templates that the first connection missed.
  navigation.start({page("templates").domain, "templates"});
  server.rejectTemplates = false;
  sync.refresh();
  TEST_CHECK(snapshotReady(2s));
  sync.applyRefresh();
  TEST_CHECK(model.builtinTemplates.size() == 2);
}
