#include "palette_watcher.h"

#include "core/log.h"
#include "ui/toml_palette.h"
#include "util/file_utils.h"

namespace calc {
  namespace fs = std::filesystem;

  PaletteWatcher::PaletteWatcher() {
    const auto dir = FileUtils::configDir();
    if (!dir.empty()) {
      m_file = fs::path(dir) / "colors.toml";
      reload();
    }
  }

  void PaletteWatcher::watch(const fs::path& path) {
    m_watches.push_back(m_watcher.watch(
        path, [this] { m_debounce.start(std::chrono::milliseconds(100), [this] { reload(); }); },
        FileWatcher::WatchTrigger::PathChanged
    ));
  }

  void PaletteWatcher::reload() {
    for (auto id : m_watches) {
      m_watcher.unwatch(id);
    }
    m_watches.clear();

    // The first template write can create the entire config directory while we're running.
    std::error_code ec;
    auto folder = m_file.parent_path();
    while (folder.has_relative_path() && !fs::is_directory(folder.parent_path(), ec)) {
      folder = folder.parent_path();
    }
    watch(folder);
    if (fs::is_directory(m_file.parent_path(), ec)) {
      watch(m_file);
      // Template writers replace a linked file at its target.
      const auto target = fs::weakly_canonical(m_file, ec);
      if (!ec && target != m_file) {
        watch(target);
      }
    }
    if (auto colors = ui::TomlPalette{}.load(m_file)) {
      setPalette(*colors);
      setResolvedThemeLight(isLightPalette());
    } else {
      Logger("palette").warn("{}", colors.error());
    }
  }
} // namespace calc
