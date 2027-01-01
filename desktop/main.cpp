#include "app/application.h"
#include "app/shell_library.h"
#include "cli/desktop.h"
#include "config/file_lock.h"
#include "recovery/controller.h"
#include "scripting/plugin_registry.h"

#include <chrono>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <string>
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
  // Keep "." as the decimal separator process-wide: C number parsing and formatting, in Luau and other libraries,
  // otherwise follows the user's locale.
  std::setlocale(LC_NUMERIC, "C");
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
  pollen::desktop::recovery::RecoveryController recovery;
  if (recovery.skipPlugins()) {
    scripting::PluginRegistry::instance().disableForRun();
  }
  // Keep the run snapshot until Application has finished tearing down.
  const int status = Application(recovery).run();
  return recovery.finish(status);
}
