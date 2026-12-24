#include "icons/icon_theme_poll_source.h"

#include "core/inotify/inotify.h"
#include "icons/icon_resolver.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/inotify.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;

namespace {
  using Clock = std::chrono::steady_clock;

  constexpr std::chrono::seconds kCheckInterval{60};
  // Package managers write icons in bursts spread over seconds or minutes, and every refresh
  // rebuilds the bar. Wait until the writes have stopped for a moment, but not forever.
  constexpr std::chrono::milliseconds kDebounceInterval{2000};
  constexpr std::chrono::milliseconds kMaxDebounceInterval{30000};
  constexpr std::uint32_t kCompletedFileChange = IN_CLOSE_WRITE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO;
  constexpr std::uint32_t kDirectoryChange = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO;

  enum WatchRole : std::uint8_t {
    WatchBaseDir = 1U << 0U,
    WatchThemeRoot = 1U << 1U,
    WatchIconDir = 1U << 2U,
  };

  struct Watch {
    std::uint8_t roles = 0;
    std::unordered_set<std::string> files;
  };

  bool hasRole(std::uint8_t roles, WatchRole role) { return (roles & static_cast<std::uint8_t>(role)) != 0; }

  bool isIconFile(std::string_view name) { return name.ends_with(".svg") || name.ends_with(".png"); }

  int millisecondsUntil(Clock::time_point deadline, Clock::time_point now) {
    if (now >= deadline) {
      return 0;
    }
    return static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count());
  }
} // namespace

struct IconThemePollSource::Impl {
  Inotify inotify;
  std::function<void()> changeCallback;
  std::vector<fs::path> preferences;
  std::function<std::string()> readTheme;
  std::unordered_map<int, Watch> watches;
  Clock::time_point nextCheck = Clock::now() + kCheckInterval;
  Clock::time_point debounceUntil;
  Clock::time_point firstPendingAt;
  bool contentPending = false;
  bool metadataPending = false;

  Impl() { resetWatches(); }

  void resetWatches() {
    for (const auto& watch : watches) {
      inotify.unwatch(watch.first);
    }
    watches.clear();

    std::unordered_map<std::string, Watch> desired;
    const auto paths = IconResolver::themeWatchPaths();
    for (const auto& path : paths.baseDirs) {
      desired[path].roles |= WatchBaseDir;
    }
    for (const auto& path : paths.themeRoots) {
      desired[path].roles |= WatchThemeRoot;
    }
    for (const auto& path : paths.iconDirs) {
      desired[path].roles |= WatchIconDir;
    }

    for (const auto& file : preferences) {
      auto target = file;
      std::error_code ec;
      while (
          target.has_parent_path() && target != target.parent_path() && !fs::is_directory(target.parent_path(), ec)) {
        target = target.parent_path();
      }
      desired[target.parent_path().string()].files.insert(target.filename().string());
    }

    constexpr std::uint32_t mask =
        IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF;
    for (auto& [path, watch] : desired) {
      std::error_code ec;
      if (!fs::is_directory(path, ec)) {
        continue;
      }
      const auto wd = inotify.watch(path, mask);
      if (wd.has_value()) {
        auto& active = watches[*wd];
        active.roles |= watch.roles;
        active.files.merge(watch.files);
      }
    }
  }

  void queueChange(bool content, bool metadata) {
    const auto now = Clock::now();
    if (!contentPending && !metadataPending) {
      firstPendingAt = now;
    }
    contentPending = contentPending || content;
    metadataPending = metadataPending || metadata;
    debounceUntil = std::min(now + kDebounceInterval, firstPendingAt + kMaxDebounceInterval);
  }

  void handleEvent(const inotify_event* event) {
    if ((event->mask & IN_Q_OVERFLOW) != 0) {
      queueChange(true, true);
      return;
    }
    const auto it = watches.find(event->wd);
    if (it == watches.end()) {
      return;
    }

    const auto& watch = it->second;
    const std::string_view name = event->len > 0 ? std::string_view(event->name) : std::string_view{};
    const bool completedFileChange = (event->mask & kCompletedFileChange) != 0;
    const bool directoryChange = (event->mask & IN_ISDIR) != 0 && (event->mask & kDirectoryChange) != 0;
    bool content = false;
    bool metadata = (event->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) != 0;

    if (hasRole(watch.roles, WatchBaseDir) && directoryChange) {
      metadata = true;
    }
    if (hasRole(watch.roles, WatchThemeRoot) && completedFileChange) {
      metadata = metadata || name == "index.theme";
    }
    if (hasRole(watch.roles, WatchIconDir)) {
      content = content
          || (completedFileChange && isIconFile(name))
          || (hasRole(watch.roles, WatchThemeRoot) && directoryChange);
    }
    if (!watch.files.empty() && (completedFileChange || directoryChange) && watch.files.contains(std::string(name))) {
      metadata = true;
    }
    if (content || metadata) {
      queueChange(content, metadata);
    }
  }

  void updateWatches(bool changed) {
    resetWatches();
    if (changed && changeCallback) {
      changeCallback();
    }
  }

  void applyPendingChange() {
    const bool hadContent = std::exchange(contentPending, false);
    const bool hadMetadata = std::exchange(metadataPending, false);
    bool changed = hadMetadata && readTheme && IconResolver::setThemeName(readTheme());
    if (hadContent) {
      IconResolver::invalidateThemeContent();
      changed = true;
    } else if (hadMetadata && !changed) {
      changed = IconResolver::checkThemePlanChanged();
    }
    updateWatches(changed);
  }
};

IconThemePollSource::IconThemePollSource() : m_impl(std::make_unique<Impl>()) {}

IconThemePollSource::~IconThemePollSource() = default;

void IconThemePollSource::watchPreferences(std::vector<fs::path> files, std::function<std::string()> readTheme) {
  m_impl->preferences = std::move(files);
  m_impl->readTheme = std::move(readTheme);
  m_impl->resetWatches();
}

void IconThemePollSource::setThemeName(std::string name) {
  if (IconResolver::setThemeName(std::move(name))) {
    m_impl->updateWatches(true);
  }
}

void IconThemePollSource::setChangeCallback(std::function<void()> callback) {
  m_impl->changeCallback = std::move(callback);
}

int IconThemePollSource::pollTimeoutMs() const {
  const auto now = Clock::now();
  int timeout = millisecondsUntil(m_impl->nextCheck, now);
  if (m_impl->contentPending || m_impl->metadataPending) {
    timeout = std::min(timeout, millisecondsUntil(m_impl->debounceUntil, now));
  }
  return timeout;
}

void IconThemePollSource::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (m_impl->inotify.fd() >= 0 && startIdx < fds.size() && (fds[startIdx].revents & POLLIN) != 0) {
    m_impl->inotify.drain([this](const inotify_event* event) { m_impl->handleEvent(event); });
  }

  auto now = Clock::now();
  if ((m_impl->contentPending || m_impl->metadataPending) && now >= m_impl->debounceUntil) {
    m_impl->applyPendingChange();
    now = Clock::now();
  }
  if (now >= m_impl->nextCheck) {
    m_impl->nextCheck = now + kCheckInterval;
    const bool changed =
        (m_impl->readTheme && IconResolver::setThemeName(m_impl->readTheme())) || IconResolver::checkThemeChanged();
    if (changed) {
      m_impl->updateWatches(true);
    }
  }
}

void IconThemePollSource::doAddPollFds(std::vector<pollfd>& fds) {
  if (m_impl->inotify.fd() >= 0) {
    fds.push_back({.fd = m_impl->inotify.fd(), .events = POLLIN, .revents = 0});
  }
}
