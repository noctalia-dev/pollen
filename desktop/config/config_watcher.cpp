#include "config/config_watcher.h"

#include "config/atomic_file.h"
#include "core/log.h"

#include <sys/inotify.h>
#include <system_error>
#include <unordered_set>

namespace pollen::desktop::config {

  namespace {

    constexpr Logger kLog("config");

    // Completed writes, renames, creates (dotfile managers create symlinks) and removals. In-progress
    // writes (IN_MODIFY) are skipped; the service debounces the steps of a multi-step save.
    constexpr std::uint32_t inotifyMask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM;

  } // namespace

  void ConfigWatcher::start(std::string configDir, std::string overridesPath) {
    m_configDir = std::move(configDir);
    m_overridesPath = std::move(overridesPath);
    if (m_configDir.empty()) {
      return;
    }

    std::error_code ec;
    std::filesystem::create_directories(m_configDir, ec);

    const auto watchId = m_inotify.watch(m_configDir.c_str(), inotifyMask);
    if (!watchId.has_value()) {
      kLog.warn("inotify_add_watch failed, hot reload disabled");
      return;
    }
    m_configWatchWd = watchId.value();

    kLog.debug("watching {} for changes", m_configDir);

    // For any *.toml entries that are symlinks, also watch the real target's parent
    // directory so that edits to the target file (e.g. via dotfile management) trigger
    // a reload even though the modification event fires in a different directory.
    std::error_code scanEc;
    for (const auto& entry : std::filesystem::directory_iterator(m_configDir, scanEc)) {
      if (entry.path().extension() != ".toml") {
        continue;
      }
      std::error_code symlinkEc;
      if (!entry.is_symlink(symlinkEc) || symlinkEc) {
        continue;
      }
      std::error_code canonEc;
      const auto real = std::filesystem::canonical(entry.path(), canonEc);
      if (canonEc) {
        continue;
      }
      const auto realDir = real.parent_path().string();
      const auto realName = real.filename().string();
      // inotify.watch is idempotent per inode: if realDir == m_configDir the
      // existing watch descriptor is returned and we simply record the extra name.
      const auto wd = m_inotify.watch(realDir.c_str(), inotifyMask);
      if (wd.has_value()) {
        m_symlinkDirWds[wd.value()].push_back(SymlinkTargetWatch{.filename = realName, .overrides = false});
        kLog.debug("watching symlink target {} in {}", realName, realDir);
      }
    }

    // Also watch the state dir for settings.toml edits (external writes).
    if (!m_overridesPath.empty()) {
      const auto overridesDir = std::filesystem::path(m_overridesPath).parent_path().string();
      const auto wd = m_inotify.watch(overridesDir.c_str(), inotifyMask);
      if (!wd.has_value()) {
        kLog.warn("inotify_add_watch failed for {}, overrides reload disabled", overridesDir);
      } else {
        kLog.debug("watching {} for changes", overridesDir);
        m_overridesWatchWd = wd.value();
      }

      const auto target = resolveAtomicWriteTarget(m_overridesPath);
      if (target.has_value() && target->throughSymlink) {
        const auto realDir = target->path.parent_path().string();
        const auto realName = target->path.filename().string();
        const auto targetWd = m_inotify.watch(realDir.c_str(), inotifyMask);
        if (targetWd.has_value()) {
          m_symlinkDirWds[targetWd.value()].push_back(SymlinkTargetWatch{.filename = realName, .overrides = true});
          kLog.debug("watching settings symlink target {} in {}", realName, realDir);
        }
      }
    }
  }

  void ConfigWatcher::refreshIncludes(
      const std::vector<std::filesystem::path>& loadedFiles, const std::vector<std::filesystem::path>& includeDirs
  ) {
    if (m_inotify.fd() < 0) {
      return;
    }

    const auto canonical = [](const std::filesystem::path& p) {
      std::error_code ec;
      const auto c = std::filesystem::weakly_canonical(p, ec);
      return (ec ? p.lexically_normal() : c).string();
    };

    // Desired = parent dir of every loaded file + every directory named in an
    // [include].files list, minus dirs already covered by the primary watches.
    std::unordered_set<std::string> desired;
    for (const auto& file : loadedFiles) {
      auto dir = canonical(file.parent_path());
      if (!dir.empty()) {
        desired.insert(std::move(dir));
      }
    }
    for (const auto& dir : includeDirs) {
      auto canon = canonical(dir);
      if (!canon.empty()) {
        desired.insert(std::move(canon));
      }
    }
    if (!m_configDir.empty()) {
      desired.erase(canonical(std::filesystem::path(m_configDir)));
    }
    if (!m_overridesPath.empty()) {
      desired.erase(canonical(std::filesystem::path(m_overridesPath).parent_path()));
    }

    // Drop watches no longer wanted.
    for (auto it = m_includeDirWatches.begin(); it != m_includeDirWatches.end();) {
      if (!desired.contains(it->first)) {
        m_inotify.unwatch(it->second);
        m_includeDirWds.erase(it->second);
        it = m_includeDirWatches.erase(it);
      } else {
        ++it;
      }
    }

    // Add newly wanted watches.
    for (const auto& dir : desired) {
      if (m_includeDirWatches.contains(dir)) {
        continue;
      }
      const auto wd = m_inotify.watch(dir.c_str(), inotifyMask);
      if (!wd.has_value()) {
        continue;
      }
      // inotify_add_watch is idempotent per inode: if this dir is already watched by
      // the config/overrides/symlink-target watches, the existing wd comes back. Do
      // not record it (and never remove it); its original owner manages its lifetime.
      if (wd == m_configWatchWd || wd == m_overridesWatchWd || m_symlinkDirWds.contains(*wd)) {
        continue;
      }
      m_includeDirWatches.emplace(dir, *wd);
      m_includeDirWds.insert(*wd);
      kLog.debug("watching include directory {}", dir);
    }
  }

  ConfigWatcher::Changes ConfigWatcher::drain() {
    Changes changes;
    if (m_inotify.fd() < 0) {
      return changes;
    }

    m_inotify.drain([this, &changes](const inotify_event* event) {
      if (event->len > 0) {
        const std::string_view name{event->name};
        if (event->wd == m_configWatchWd && name.ends_with(".toml")) {
          changes.config = true;
        }

        if (event->wd == m_overridesWatchWd) {
          const auto overridesFilename = std::filesystem::path(m_overridesPath).filename().string();
          if (name == overridesFilename) {
            changes.overrides = true;
          }
        }

        // Check whether this event comes from a symlink-target directory.
        const auto symIt = m_symlinkDirWds.find(event->wd);
        if (symIt != m_symlinkDirWds.end()) {
          for (const auto& watched : symIt->second) {
            if (name != watched.filename) {
              continue;
            }
            if (watched.overrides) {
              changes.overrides = true;
            } else {
              changes.config = true;
            }
          }
        }

        // Any *.toml change in a watched [include] directory is a config change.
        if (m_includeDirWds.contains(event->wd) && name.ends_with(".toml")) {
          changes.config = true;
        }
      }
    });
    return changes;
  }

} // namespace pollen::desktop::config
