#include "icons/icon_theme_path_index.h"

#include "core/deferred_call.h"
#include "core/files/xdg_data_dirs.h"
#include "core/log.h"
#include "icons/status_icon.h"
#include "util/string_utils.h"

#include <cstdlib>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace {

  constexpr Logger kLog("tray");

  // Canonical form catches symlinked twins; the lexical form still matches when
  // canonicalization fails (an unreadable parent, a dangling link). An empty
  // canonical form means "no canonical answer", never "matches everything".
  struct PathForms {
    fs::path canonical;
    fs::path lexical;
  };

  fs::path stripTrailingSlash(fs::path path) {
    path = path.lexically_normal();
    return path.has_filename() ? path : path.parent_path();
  }

  PathForms pathForms(const fs::path& path) {
    std::error_code ec;
    fs::path canonical = fs::weakly_canonical(path, ec);
    if (ec) {
      canonical.clear();
    } else {
      canonical = stripTrailingSlash(std::move(canonical));
    }
    return {.canonical = std::move(canonical), .lexical = stripTrailingSlash(path)};
  }

  bool isAtOrUnder(const fs::path& child, const fs::path& parent) {
    if (child.empty() || parent.empty()) {
      return false;
    }
    const fs::path relative = child.lexically_relative(parent);
    return !relative.empty() && *relative.begin() != "..";
  }

  bool coveredByRoot(const PathForms& probe, const PathForms& root) {
    if (!probe.canonical.empty() && !root.canonical.empty() && isAtOrUnder(probe.canonical, root.canonical)) {
      return true;
    }
    if (isAtOrUnder(probe.lexical, root.lexical)) {
      return true;
    }
    return (!probe.canonical.empty() && isAtOrUnder(probe.canonical, root.lexical))
        || (!root.canonical.empty() && isAtOrUnder(probe.lexical, root.canonical));
  }

} // namespace

bool status_icons::isSystemIconRoot(const fs::path& path) {
  const PathForms probe = pathForms(path);

  if (const char* home = std::getenv("HOME");
      home && *home && coveredByRoot(probe, pathForms(fs::path(home) / ".icons"))) {
    return true;
  }
  for (const auto& dataDir : xdg_paths::dataDirs()) {
    for (const char* leaf : {"/icons", "/pixmaps"}) {
      if (coveredByRoot(probe, pathForms(fs::path(dataDir + leaf)))) {
        return true;
      }
    }
  }
  return false;
}

status_icons::ThemePathIndex status_icons::buildThemePathIndex(const fs::path& root) {
  ThemePathIndex index;

  std::error_code ec;
  if (!fs::is_directory(root, ec)) {
    return index;
  }
  if (isSystemIconRoot(root)) {
    kLog.debug("ignoring tray icon theme path '{}': it is at or below a system icon root", root.string());
    return index;
  }

  std::size_t scanned = 0;
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
       !ec && it != end; it.increment(ec)) {
    if (ec) {
      continue;
    }
    if (++scanned > kThemePathMaxEntries) {
      kLog.warn("tray icon theme path '{}' is too large to index; stopping the scan", root.string());
      break;
    }

    std::error_code dirEc;
    if (it->is_directory(dirEc) && !dirEc) {
      const std::string name = StringUtils::toLower(it->path().filename().string());
      if (it.depth() >= kThemePathMaxDepth || name.contains("cursor")) {
        it.disable_recursion_pending();
      }
      continue;
    }
    if (!it->is_regular_file(dirEc)) {
      continue;
    }

    const fs::path path = it->path();
    const auto extension = StringUtils::toLower(path.extension().string());
    if (extension != ".svg" && extension != ".png") {
      continue;
    }

    // A real filename wins over aliases regardless of directory iteration order.
    const std::string stem = path.stem().string();
    index.insert_or_assign(stem, path.string());
    for (const auto& variant : identifierVariants(stem)) {
      index.try_emplace(variant, path.string());
    }
  }

  return index;
}

status_icons::ThemePathIconStore& status_icons::ThemePathIconStore::instance() {
  static ThemePathIconStore store;
  return store;
}

status_icons::ThemePathIconStore::ThemePathIconStore() = default;

status_icons::ThemePathIconStore::~ThemePathIconStore() {
  {
    std::scoped_lock lock(m_mutex);
    m_shutdown = true;
  }
  m_cv.notify_all();
  if (m_worker.joinable()) {
    m_worker.join();
  }
}

std::string status_icons::ThemePathIconStore::resolve(std::string_view themePath, std::string_view iconName) {
  if (themePath.empty() || iconName.empty()) {
    return {};
  }

  std::string key(themePath);
  bool startWorker = false;
  {
    std::scoped_lock lock(m_mutex);
    if (const auto it = m_indexes.find(key); it != m_indexes.end()) {
      for (const auto& variant : identifierVariants(iconName)) {
        if (const auto found = it->second.find(variant); found != it->second.end()) {
          return found->second;
        }
      }
      return {};
    }
    if (!m_pending.insert(key).second) {
      return {};
    }
    m_queue.push_back(std::move(key));
    startWorker = !std::exchange(m_workerStarted, true);
  }
  if (startWorker) {
    m_worker = std::thread([this] { workerLoop(); });
  }
  m_cv.notify_one();
  return {};
}

std::uint64_t status_icons::ThemePathIconStore::addListener(std::function<void()> callback) {
  std::scoped_lock lock(m_mutex);
  const std::uint64_t id = m_nextListenerId++;
  m_listeners.emplace(id, std::move(callback));
  return id;
}

void status_icons::ThemePathIconStore::removeListener(std::uint64_t id) {
  std::scoped_lock lock(m_mutex);
  m_listeners.erase(id);
}

void status_icons::ThemePathIconStore::notifyListeners() {
  std::vector<std::pair<std::uint64_t, std::function<void()>>> callbacks;
  {
    std::scoped_lock lock(m_mutex);
    callbacks.reserve(m_listeners.size());
    for (const auto& [id, callback] : m_listeners) {
      callbacks.emplace_back(id, callback);
    }
  }

  // One listener can destroy another's owner, so re-check membership before each
  // call, and never hold the lock across a call, since listeners may remove themselves.
  for (const auto& [id, callback] : callbacks) {
    {
      std::scoped_lock lock(m_mutex);
      if (!m_listeners.contains(id)) {
        continue;
      }
    }
    callback();
  }
}

void status_icons::ThemePathIconStore::workerLoop() {
  while (true) {
    std::string path;
    {
      std::unique_lock lock(m_mutex);
      m_cv.wait(lock, [this] { return m_shutdown || !m_queue.empty(); });
      if (m_shutdown) {
        return;
      }
      path = std::move(m_queue.back());
      m_queue.pop_back();
    }

    ThemePathIndex index = buildThemePathIndex(path);
    {
      std::scoped_lock lock(m_mutex);
      m_pending.erase(path);
      m_indexes.insert_or_assign(std::move(path), std::move(index));
    }
    DeferredCall::callLater([] { instance().notifyListeners(); });
  }
}
