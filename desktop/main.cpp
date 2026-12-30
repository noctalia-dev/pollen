#include "app/application.h"
#include "app/shell_library.h"
#include "cli/desktop.h"
#include "config/file_lock.h"
#include "core/application_identity.h"
#include "core/log.h"
#include "pollen_recovery.h"
#include "recovery/diagnostics.h"
#include "recovery/heartbeat.h"
#include "recovery/report.h"
#include "recovery/restart.h"
#include "scripting/plugin_registry.h"

#include <chrono>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <string>
#include <unistd.h>
#ifdef POLLEN_USE_JEMALLOC
#include <jemalloc/jemalloc.h>
#elifdef __GLIBC__
#include <malloc.h>
#endif

#ifdef POLLEN_USE_JEMALLOC
// jemalloc reads this before its first allocation; the background thread decays
// unused pages even while the desktop is idle.
const char* malloc_conf = "background_thread:true,narenas:2,dirty_decay_ms:1000,muzzy_decay_ms:5000,lg_tcache_max:12";
#endif

namespace {
  // One desktop per compositor session. A nested compositor has its own Wayland socket, so its own lock.
  std::string instanceLockPath() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const char* display = std::getenv("WAYLAND_DISPLAY");
    // WAYLAND_DISPLAY may also be an absolute socket path.
    const std::string name = std::filesystem::path(display && *display ? display : "wayland-0").filename().string();
    return std::string(runtime && *runtime ? runtime : "/tmp") + "/pollen-desktop-" + name + ".lock";
  }
} // namespace

int main(int argc, char* argv[]) {
#if defined(__GLIBC__) && !defined(POLLEN_USE_JEMALLOC)
  // glibc otherwise gives each worker thread its own arena, up to eight per core.
  mallopt(M_ARENA_MAX, 2);
#endif
  std::setlocale(LC_ALL, "");
  configureSharedLibrary();

  if (argc > 1) {
    return pollen::desktop::cli::runDesktopCommand({argv + 1, argv + argc});
  }
  // Taken before Application loads any stored state. The wait lets a restart outlast the old instance's shutdown.
  FileLock instanceLock;
  if (!instanceLock.acquire(instanceLockPath(), std::chrono::seconds(5))) {
    std::println(stderr, "pollen-desktop is already running in this Wayland session");
    return 1;
  }
  const auto logRunVariable = applicationEnvVar("LOG_RUN");
  const char* start = std::getenv(logRunVariable.c_str());
  const auto run = pollen::desktop::recovery::logRun(start ? start : "", getpid());
  initLogFile(run);
  unsetenv(logRunVariable.c_str());
  if (pollen::desktop::recovery::takeSkipPlugins() && !run.empty()) {
    scripting::PluginRegistry::instance().disableForRun();
  }
  const auto helperVariable = applicationEnvVar("RECOVERY");
  const char* helper = std::getenv(helperVariable.c_str());
  const std::string recoveryProgram = helper ? helper : "";
  unsetenv(helperVariable.c_str());
  pollen::desktop::recovery::RunDiagnostics diagnostics(run, scripting::PluginRegistry::instance().disabled());
  int status = EXIT_FAILURE;
  {
    Application app;
    pollen::desktop::recovery::Heartbeat heartbeat;
    status = app.run(!run.empty(), diagnostics, [&] {
      if (!run.empty() && !recoveryProgram.empty()) {
        heartbeat.start(recoveryProgram, diagnostics);
      }
    });
  }
  if (status == EXIT_SUCCESS || status == POLLEN_RESTART_DESKTOP) {
    diagnostics.discard();
  }
  return status;
}
