#pragma once

#include "core/files/file_watcher.h"
#include "core/timer_manager.h"

namespace calc {
  class PaletteWatcher {
  public:
    PaletteWatcher();
    int fd() const { return m_watcher.fd(); }
    void dispatch() { m_watcher.dispatch(); }

  private:
    void reload();
    void watch(const std::filesystem::path& path);

    std::filesystem::path m_file;
    FileWatcher m_watcher;
    std::vector<FileWatcher::WatchId> m_watches;
    Timer m_debounce;
  };
} // namespace calc
