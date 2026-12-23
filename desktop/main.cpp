#include "app/application.h"
#include "app/shell_library.h"
#include "cli/desktop.h"

#include <clocale>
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
  Application app;
  app.run();
  return 0;
}
