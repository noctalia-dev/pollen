#pragma once

#include "core/inotify/inotify.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pollen::desktop::config {

  // inotify watches for hot reload: the config dir, the overrides file's dir, symlink targets of
  // both, and directories holding [include]d files. Reports which side changed; the caller owns
  // debouncing and reloading.
  class ConfigWatcher {
  public:
    struct Changes {
      bool config = false;
      bool overrides = false;
    };

    // No-op when `configDir` is empty; logs and leaves hot reload disabled if the watch fails.
    void start(std::string configDir, std::string overridesPath);
    // Reconciles include-dir watches against the last load: the parent dir of every loaded file
    // plus every directory named in an [include].files list. No-op when not started.
    void refreshIncludes(
        const std::vector<std::filesystem::path>& loadedFiles, const std::vector<std::filesystem::path>& includeDirs
    );
    [[nodiscard]] int fd() const noexcept { return m_inotify.fd(); }
    [[nodiscard]] Changes drain();

  private:
    struct SymlinkTargetWatch {
      std::string filename;
      bool overrides = false;
    };

    Inotify m_inotify;
    std::string m_configDir;
    std::string m_overridesPath;
    int m_configWatchWd = -1;
    int m_overridesWatchWd = -1;
    // Extra watches on symlink-target directories: wd -> list of filenames to match.
    std::unordered_map<int, std::vector<SymlinkTargetWatch>> m_symlinkDirWds;
    // Include-dir watches match dir-wide (any *.toml), unlike the per-file symlink watches.
    std::unordered_set<int> m_includeDirWds;
    // Canonical directory path -> watch descriptor, for diffing on reload.
    std::unordered_map<std::string, int> m_includeDirWatches;
  };

} // namespace pollen::desktop::config
