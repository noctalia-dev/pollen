#include "icons/icon_resolver.h"

#include "core/files/xdg_data_dirs.h"
#include "core/log.h"
#include "icons/app_identity.h"
#include "icons/icon_theme_cache.h"
#include "icons/icon_theme_config.h"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;

// What one search directory contains, read once and shared by all resolvers.
struct IconDirIndex {
  std::shared_ptr<const IconThemeCache> cache;
  std::uint16_t cacheDirectory = 0;
  // Sorted name hashes, used when GTK's cache doesn't cover the directory.
  std::vector<std::size_t> entryHashes;
};

// GTK's cache for a theme root, if it has a valid one, and the names in the root itself.
struct IconThemeRoot {
  std::shared_ptr<const IconThemeCache> cache;
  // Sorted name hashes.
  std::vector<std::size_t> entryHashes;
};

// Built under IconThemeState::mutex and never mutated afterwards, so every resolver shares one instance.
struct IconThemePlan {
  std::vector<std::string> baseDirs;
  std::vector<std::string> themeRoots;
  std::vector<IconSearchDir> searchDirs;
  std::vector<std::string> pixmapDirs;
  std::string activeTheme;
  // The active theme's index.theme sets FollowsColorScheme.
  bool followsColorScheme = false;
  std::string planSignature;
  std::string contentSignature;
};

namespace {

  constexpr Logger kLog("icon-resolver");
  constexpr std::string_view kSvgExtension = ".svg";
  constexpr std::string_view kPngExtension = ".png";
  // Image flags in GTK's icon-theme.cache.
  constexpr std::uint16_t kCacheSvgFlag = 1 << 1;
  constexpr std::uint16_t kCachePngFlag = 1 << 2;

  void pushUniqueDir(std::vector<IconSearchDir>& dirs, IconSearchDir dir) {
    if (dir.path.empty()) {
      return;
    }
    if (!std::ranges::contains(dirs, dir.path, &IconSearchDir::path)) {
      dirs.push_back(std::move(dir));
    }
  }

  // Nominal size encoded in a well-known subdir name like "48x48" or "scalable".
  int sizeFromDirName(std::string_view dirName) {
    if (dirName.contains("scalable")) {
      return 0;
    }
    int size = 0;
    for (char c : dirName) {
      if (c >= '0' && c <= '9') {
        size = size * 10 + (c - '0');
      } else if (size > 0) {
        break;
      }
    }
    return size;
  }

  // Shared across all IconResolver instances, including thread_local ones on
  // script worker threads; every access goes through `mutex`.
  struct IconThemeState {
    std::mutex mutex;
    bool initialized = false;
    std::uint64_t generation = 1;
    std::shared_ptr<const IconThemePlan> plan;
    std::string themeName;
    // Parallel to plan.searchDirs; each index is built on first use.
    std::vector<std::shared_ptr<const IconDirIndex>> dirIndexes;
    std::unordered_map<std::string, std::shared_ptr<const IconThemeRoot>> themeRoots;
    // Bumped when the indexes are dropped, so one that was being built at the time isn't kept.
    std::uint64_t indexEpoch = 0;
  };

  // Requires state.mutex to be held.
  void startGenerationLocked(IconThemeState& state) {
    ++state.generation;
    state.dirIndexes.clear();
    state.themeRoots.clear();
  }

  IconThemeState& iconThemeState() {
    static IconThemeState state;
    return state;
  }

  void pushUnique(std::vector<std::string>& values, std::string value) {
    if (value.empty()) {
      return;
    }
    if (!std::ranges::contains(values, value)) {
      values.push_back(std::move(value));
    }
  }

  bool pathExists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path, ec);
  }

  bool isSymbolicIconName(std::string_view name) {
    if (const auto slash = name.find_last_of('/'); slash != std::string_view::npos) {
      name.remove_prefix(slash + 1);
    }
    return name.ends_with("-symbolic")
        || name.ends_with("-symbolic.svg")
        || name.ends_with("-symbolic.SVG")
        || name.ends_with("-symbolic.png")
        || name.ends_with("-symbolic.PNG");
  }

  bool pathIsDirectory(const fs::path& path) {
    std::error_code ec;
    const bool isDirectory = fs::is_directory(path, ec);
    if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted) {
      static std::mutex logMutex;
      static std::unordered_set<std::string> loggedPaths;
      std::scoped_lock lock(logMutex);
      const std::string pathString = path.string();
      if (loggedPaths.emplace(pathString).second) {
        kLog.warn("cannot access icon directory '{}': {}", pathString, ec.message());
      }
    }
    return isDirectory;
  }

  std::vector<std::string> iconBaseDirs(const std::vector<std::string>& dataDirs) {
    std::vector<std::string> roots;
    if (!dataDirs.empty()) {
      pushUnique(roots, dataDirs.front() + "/icons");
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
      pushUnique(roots, std::string(home) + "/.icons");
    }
    for (std::size_t i = dataDirs.empty() ? 0 : 1; i < dataDirs.size(); ++i) {
      pushUnique(roots, dataDirs[i] + "/icons");
    }
    return roots;
  }

  std::vector<std::string> pixmapDirs(const std::vector<std::string>& dataDirs) {
    std::vector<std::string> roots;
    for (const auto& dataDir : dataDirs) {
      pushUnique(roots, dataDir + "/pixmaps");
    }
    return roots;
  }

  void appendPathIdentity(std::string& signature, std::string_view kind, const std::string& path) {
    signature += kind;
    signature += path;
    signature += ':';
    std::error_code ec;
    const auto canonical = fs::weakly_canonical(path, ec);
    signature += ec ? "missing" : canonical.string();
    signature += '\n';
  }

  std::string planSignatureFor(const IconThemePlan& plan) {
    std::string signature = plan.activeTheme;
    signature += plan.followsColorScheme ? "\nfollows-color-scheme\n" : "\n";
    for (const auto& root : plan.baseDirs) {
      appendPathIdentity(signature, "base:", root);
    }
    for (const auto& root : plan.themeRoots) {
      appendPathIdentity(signature, "theme:", root);
    }
    for (const auto& dir : plan.searchDirs) {
      signature += "search:";
      signature += dir.path;
      signature += ':';
      signature += std::to_string(dir.size);
      signature += dir.scalable ? ":scalable:" : ":fixed:";
      signature += dir.theme;
      signature += ':';
      signature += std::to_string(dir.minSize);
      signature += ':';
      signature += std::to_string(dir.maxSize);
      signature += '\n';
    }
    for (const auto& dir : plan.pixmapDirs) {
      appendPathIdentity(signature, "pixmap:", dir);
    }
    return signature;
  }

  std::string contentSignatureFor(const IconThemePlan& plan) {
    std::string signature;
    const auto appendDirectory = [&](const std::string& path) {
      signature += path;
      signature += ':';
      std::error_code ec;
      const auto modified = fs::last_write_time(path, ec);
      if (ec) {
        signature += "missing";
      } else {
        signature += std::to_string(static_cast<std::int64_t>(modified.time_since_epoch().count()));
      }
      signature += '\n';
    };
    for (const auto& dir : plan.searchDirs) {
      appendDirectory(dir.path);
    }
    for (const auto& dir : plan.baseDirs) {
      appendDirectory(dir);
    }
    for (const auto& dir : plan.pixmapDirs) {
      appendDirectory(dir);
    }
    return signature;
  }

  void buildThemeSearchPaths(
      const std::string& themeName, const std::vector<std::string>& baseDirs, std::set<std::string>& visited,
      std::vector<std::string>& themeRoots, std::vector<IconSearchDir>& searchDirs
  ) {
    if (visited.contains(themeName)) {
      return;
    }
    visited.insert(themeName);

    std::vector<std::string> roots;
    std::vector<IconSearchDir> dirs;
    std::vector<std::string> parents;
    for (const auto& base : baseDirs) {
      const std::string themeRoot = std::format("{}/{}", base, themeName);
      if (!pathIsDirectory(themeRoot)) {
        continue;
      }
      pushUnique(themeRoots, themeRoot);
      roots.push_back(themeRoot);
      if (dirs.empty()) {
        auto [parsedDirs, inherits] = icon_theme::parseIndexTheme(themeRoot);
        if (!parsedDirs.empty()) {
          dirs = std::move(parsedDirs);
          parents = std::move(inherits);
        } else {
          for (const auto& parent : inherits) {
            pushUnique(parents, parent);
          }
        }
      }
    }

    // The first index.theme describes every root of this logical theme.
    for (const auto& themeRoot : roots) {
      if (dirs.empty()) {
        // No index.theme — fall back to common paths so the theme isn't silently skipped
        for (const char* path :
             {"/scalable/apps/", "/512x512/apps/", "/256x256/apps/", "/128x128/apps/", "/64x64/apps/", "/48x48/apps/",
              "/32x32/apps/", "/"}) {
          const std::string_view name(path);
          pushUniqueDir(
              searchDirs,
              IconSearchDir{
                  .path = themeRoot + path,
                  .size = sizeFromDirName(name),
                  .scalable = name.contains("scalable"),
                  .theme = themeName,
                  .minSize = sizeFromDirName(name),
                  .maxSize = sizeFromDirName(name)
              }
          );
        }
      } else {
        for (const auto& dir : dirs) {
          pushUniqueDir(
              searchDirs,
              IconSearchDir{
                  .path = themeRoot + "/" + dir.path + "/",
                  .size = dir.size,
                  .scalable = dir.scalable,
                  .theme = themeName,
                  .minSize = dir.minSize,
                  .maxSize = dir.maxSize
              }
          );
        }
      }
    }
    for (const auto& parent : parents) {
      buildThemeSearchPaths(parent, baseDirs, visited, themeRoots, searchDirs);
    }
  }

  IconThemePlan buildThemePlan(const std::string& themeName) {
    IconThemePlan plan;
    const auto dataDirs = xdg_paths::dataDirs();
    plan.baseDirs = iconBaseDirs(dataDirs);
    plan.pixmapDirs = pixmapDirs(dataDirs);

    std::set<std::string> visited;

    const bool exists = !themeName.empty() && std::ranges::any_of(plan.baseDirs, [&](const std::string& base) {
      return pathIsDirectory(std::format("{}/{}", base, themeName));
    });
    if (exists) {
      plan.activeTheme = themeName;
      plan.followsColorScheme = icon_theme::themeFollowsColorScheme(plan.baseDirs, themeName);
      buildThemeSearchPaths(themeName, plan.baseDirs, visited, plan.themeRoots, plan.searchDirs);
    }

    // hicolor is the mandatory base theme, but rarely has folder and file type icons. Adwaita does.
    for (const char* fallback : {"hicolor", "Adwaita"}) {
      buildThemeSearchPaths(fallback, plan.baseDirs, visited, plan.themeRoots, plan.searchDirs);
    }
    plan.planSignature = planSignatureFor(plan);
    plan.contentSignature = contentSignatureFor(plan);
    return plan;
  }

  // Requires state.mutex to be held.
  void ensureThemeStateLocked(IconThemeState& state) {
    if (!state.initialized) {
      state.plan = std::make_shared<const IconThemePlan>(buildThemePlan(state.themeName));
      state.initialized = true;
    }
  }

  bool updateThemeStateLocked(IconThemeState& state, bool includeContentChanges) {
    auto next = std::make_shared<const IconThemePlan>(buildThemePlan(state.themeName));
    if (!state.initialized) {
      state.plan = std::move(next);
      state.initialized = true;
      return false;
    }
    const bool changed = next->planSignature != state.plan->planSignature
        || (includeContentChanges && next->contentSignature != state.plan->contentSignature);
    state.plan = std::move(next);
    if (changed) {
      startGenerationLocked(state);
    }
    return changed;
  }

} // namespace

IconResolver::IconResolver(bool cacheMissing) : m_cacheMissing(cacheMissing) { rebuild(); }

IconResolver::IconResolver() : IconResolver(false) {}

bool IconResolver::setThemeName(std::string name) {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  if (state.initialized && state.themeName == name) {
    return false;
  }
  state.themeName = std::move(name);
  return updateThemeStateLocked(state, false);
}

bool IconResolver::checkThemeChanged() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  return updateThemeStateLocked(state, true);
}

bool IconResolver::checkThemePlanChanged() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  return updateThemeStateLocked(state, false);
}

void IconResolver::invalidateThemeContent() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  state.plan = std::make_shared<const IconThemePlan>(buildThemePlan(state.themeName));
  state.initialized = true;
  startGenerationLocked(state);
}

IconThemeWatchPaths IconResolver::themeWatchPaths() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  ensureThemeStateLocked(state);
  IconThemeWatchPaths paths{
      .baseDirs = state.plan->baseDirs,
      .themeRoots = state.plan->themeRoots,
      .iconDirs = state.plan->pixmapDirs,
  };
  paths.iconDirs.reserve(paths.iconDirs.size() + state.plan->searchDirs.size());
  for (const auto& dir : state.plan->searchDirs) {
    pushUnique(paths.iconDirs, dir.path);
  }
  return paths;
}

std::uint64_t IconResolver::themeGeneration() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  ensureThemeStateLocked(state);
  return state.generation;
}

std::string IconResolver::activeThemeName() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  ensureThemeStateLocked(state);
  return state.plan->activeTheme;
}

std::vector<std::string> IconResolver::colorSchemeThemeRoots() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  ensureThemeStateLocked(state);
  return state.plan->followsColorScheme ? state.plan->themeRoots : std::vector<std::string>{};
}

void IconResolver::rebuild() {
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  ensureThemeStateLocked(state);
  m_plan = state.plan;
  m_cache.clear();
  m_symbolicPreferredCache.clear();
  m_missingCache.clear();
  m_dirIndexes.assign(m_plan->searchDirs.size(), nullptr);
  m_generation = state.generation;
}

void IconResolver::ensureFresh() {
  if (m_generation != themeGeneration()) {
    rebuild();
  }
}

const std::string& IconResolver::resolve(const std::string& iconName, int targetSize) {
  if (iconName.empty()) {
    return m_empty;
  }
  ensureFresh();
  const std::string key = iconName + '\x1F' + std::to_string(std::max(0, targetSize));
  auto it = m_cache.find(key);
  if (it != m_cache.end()) {
    if (iconName.front() != '/' || pathExists(it->second)) {
      return it->second;
    }
    m_cache.erase(it);
  }
  const bool canCacheMissing = m_cacheMissing && iconName.front() != '/';
  if (canCacheMissing && m_missingCache.contains(key)) {
    return m_empty;
  }
  auto icon = findIcon(iconName, targetSize);
  if (icon.empty()) {
    if (canCacheMissing) {
      m_missingCache.emplace(key);
    }
    return m_empty;
  }
  auto [ins, _] = m_cache.emplace(key, icon);
  return ins->second;
}

ResolvedAppIcon IconResolver::resolveAppIcon(const AppIconRequest& request, int targetSize) {
  const auto lookup = [&](std::string_view name) -> ResolvedIcon {
    if (name.empty()) {
      return {};
    }
    const std::string key(name);
    return request.preferSymbolic ? resolveSymbolicPreferred(key, targetSize)
                                  : ResolvedIcon{.path = resolve(key, targetSize)};
  };
  const auto desktop = [&] -> ResolvedIcon {
    if (request.desktopIcon) {
      return lookup(*request.desktopIcon);
    }
    if (!request.appId.empty()) {
      if (const auto entry = app_identity::findDesktopEntry(request.appId, desktopEntries())) {
        return lookup(entry->icon);
      }
    }
    return {};
  };

  if (request.source == AppIconSource::DESKTOP) {
    if (auto icon = desktop(); !icon.path.empty()) {
      return {std::move(icon), {}};
    }
  }

  // Client-supplied names and app IDs are theme keys, never file paths.
  if (!request.windowIcon.contains('/')) {
    if (auto icon = lookup(request.windowIcon); !icon.path.empty()) {
      return {std::move(icon), {}};
    }
  }
  const auto& pixels = request.windowPixels;
  if (pixels && pixels->valid()) {
    return {{}, pixels};
  }

  if (request.source == AppIconSource::WINDOW) {
    if (auto icon = desktop(); !icon.path.empty()) {
      return {std::move(icon), {}};
    }
  }
  if (!request.appId.contains('/')) {
    if (auto icon = lookup(request.appId); !icon.path.empty()) {
      return {std::move(icon), {}};
    }
  }
  if (auto icon = lookup(request.bundledIcon); !icon.path.empty()) {
    return {std::move(icon), {}};
  }
  for (const auto& name : request.fallbackNames) {
    if (!name.contains('/')) {
      if (auto icon = lookup(name); !icon.path.empty()) {
        return {std::move(icon), {}};
      }
    }
  }
  return {lookup(request.fallbackIcon), {}};
}

ResolvedIcon IconResolver::resolveSymbolicPreferred(const std::string& iconName, int targetSize) {
  if (iconName.empty()) {
    return {};
  }

  ensureFresh();
  const int normalizedSize = std::max(0, targetSize);
  const bool cacheable = iconName.front() != '/';
  const std::string key = iconName + '\x1F' + std::to_string(normalizedSize);
  if (cacheable) {
    if (const auto it = m_symbolicPreferredCache.find(key); it != m_symbolicPreferredCache.end()) {
      return it->second;
    }
  }

  ResolvedIcon result;
  const bool explicitSymbolic = isSymbolicIconName(iconName);
  if (!explicitSymbolic && cacheable) {
    const std::string symbolicName = iconName + "-symbolic";
    if (const std::string& symbolic = resolve(symbolicName, normalizedSize); !symbolic.empty()) {
      result = ResolvedIcon{.path = symbolic, .symbolic = true};
    }
  }

  if (result.path.empty()) {
    if (const std::string& resolved = resolve(iconName, normalizedSize); !resolved.empty()) {
      result = ResolvedIcon{.path = resolved, .symbolic = explicitSymbolic};
    } else if (explicitSymbolic && cacheable && iconName.ends_with("-symbolic")) {
      const std::string regularName = iconName.substr(0, iconName.size() - std::string_view("-symbolic").size());
      if (const std::string& regular = resolve(regularName, normalizedSize); !regular.empty()) {
        result = ResolvedIcon{.path = regular, .symbolic = false};
      }
    }
  }

  if (cacheable && !result.path.empty()) {
    m_symbolicPreferredCache.insert_or_assign(key, result);
  }
  return result;
}

std::string IconResolver::resolveStatusVector(const std::string& iconName, int targetSize) {
  if (iconName.empty()) {
    return {};
  }
  std::string normal = resolve(iconName, std::max(1, targetSize));
  const auto isStatusVector = [](std::string_view path) {
    return path.ends_with(".svg") && (path.contains("/status/") || path.contains("/panel/"));
  };
  if (!isStatusVector(normal)) {
    return {};
  }
  if (iconName.front() == '/') {
    return normal;
  }

  const auto owner = std::ranges::find_if(m_plan->searchDirs, [&](const IconSearchDir& dir) {
    return dir.path + iconName + ".svg" == normal;
  });
  if (owner == m_plan->searchDirs.end()) {
    return normal;
  }

  targetSize = std::max(1, targetSize);
  std::string best = normal;
  int bestDistance = std::numeric_limits<int>::max();
  int bestNominalDistance = std::numeric_limits<int>::max();
  for (const auto& dir : m_plan->searchDirs) {
    if (dir.theme != owner->theme) {
      continue;
    }
    const std::string path = dir.path + iconName + ".svg";
    if (!isStatusVector(path) || !pathExists(path)) {
      continue;
    }

    // Prefer the allowed range, then its nominal artwork size. Equal candidates
    // retain the existing directory and base-root order.
    const int distance = dir.size > 0 ? std::max({0, dir.minSize - targetSize, targetSize - dir.maxSize})
                                      : std::numeric_limits<int>::max();
    const int nominalDistance = dir.size > 0 ? std::abs(dir.size - targetSize) : std::numeric_limits<int>::max();
    if (distance < bestDistance || (distance == bestDistance && nominalDistance < bestNominalDistance)) {
      best = path;
      bestDistance = distance;
      bestNominalDistance = nominalDistance;
    }
  }
  return best;
}

void IconResolver::invalidateMissingCache() {
  m_missingCache.clear();
  m_symbolicPreferredCache.clear();
  m_dirIndexes.assign(m_plan->searchDirs.size(), nullptr);
  // Drop the shared indexes too, so new lookups see the current directory contents.
  auto& state = iconThemeState();
  std::scoped_lock lock(state.mutex);
  if (state.generation == m_generation) {
    state.dirIndexes.clear();
    state.themeRoots.clear();
    ++state.indexEpoch;
  }
}

namespace {

  // Storing hashes keeps Papirus (about 300k files) to a few MB.
  std::vector<std::size_t> listEntryHashes(const std::string& path) {
    std::vector<std::size_t> hashes;
    if (DIR* handle = ::opendir(path.c_str()); handle != nullptr) {
      while (const dirent* entry = ::readdir(handle)) {
        hashes.push_back(std::hash<std::string_view>{}(entry->d_name));
      }
      ::closedir(handle);
      std::ranges::sort(hashes);
    }
    return hashes;
  }

  std::shared_ptr<const IconThemeRoot>
  sharedThemeRoot(IconThemeState& state, std::uint64_t generation, const std::string& themeRoot) {
    std::uint64_t epoch = 0;
    {
      std::scoped_lock lock(state.mutex);
      if (const auto it = state.themeRoots.find(themeRoot); it != state.themeRoots.end()) {
        return it->second;
      }
      epoch = state.indexEpoch;
    }
    auto root = std::make_shared<const IconThemeRoot>(IconThemeCache::load(themeRoot), listEntryHashes(themeRoot));
    std::scoped_lock lock(state.mutex);
    if (state.generation != generation || state.indexEpoch != epoch) {
      return root;
    }
    return state.themeRoots.try_emplace(themeRoot, std::move(root)).first->second;
  }

  std::shared_ptr<const IconDirIndex> buildDirIndex(
      IconThemeState& state, std::uint64_t generation, const IconSearchDir& dir,
      const std::vector<std::string>& baseDirs
  ) {
    auto index = std::make_shared<IconDirIndex>();
    const auto base = std::ranges::find_if(baseDirs, [&dir](const std::string& baseDir) {
      return dir.path.starts_with(std::format("{}/{}/", baseDir, dir.theme));
    });
    if (base != baseDirs.end()) {
      const std::string themeRoot = std::format("{}/{}", *base, dir.theme);
      const auto root = sharedThemeRoot(state, generation, themeRoot);
      std::string_view subdir = std::string_view(dir.path).substr(themeRoot.size() + 1);
      if (subdir.ends_with('/')) {
        subdir.remove_suffix(1);
      }
      // GTK's cache never lists the theme root, which is searched when a theme has no index.theme.
      if (subdir.empty()) {
        index->entryHashes = root->entryHashes;
        return index;
      }
      // Skip directories the root doesn't contain without an opendir; most data dirs have only a
      // few of the hundreds a theme lists.
      const std::string_view topLevel = subdir.substr(0, subdir.find('/'));
      if (!topLevel.empty()
          && !std::ranges::binary_search(root->entryHashes, std::hash<std::string_view>{}(topLevel))) {
        return index;
      }
      if (root->cache != nullptr) {
        std::error_code ec;
        const auto dirTime = fs::last_write_time(dir.path, ec);
        if (ec) {
          return index;
        }
        // Use the cache for directories no newer than it. A directory it doesn't list has no icons.
        if (dirTime <= root->cache->mtime()) {
          if (const auto cacheDirectory = root->cache->directoryIndex(subdir)) {
            index->cache = root->cache;
            index->cacheDirectory = *cacheDirectory;
          }
          return index;
        }
      }
    }
    index->entryHashes = listEntryHashes(dir.path);
    return index;
  }

} // namespace

const IconDirIndex& IconResolver::dirIndex(std::size_t searchDir) const {
  if (m_dirIndexes[searchDir] != nullptr) {
    return *m_dirIndexes[searchDir];
  }
  auto& state = iconThemeState();
  std::uint64_t epoch = 0;
  {
    std::scoped_lock lock(state.mutex);
    if (state.generation == m_generation
        && searchDir < state.dirIndexes.size()
        && state.dirIndexes[searchDir] != nullptr) {
      m_dirIndexes[searchDir] = state.dirIndexes[searchDir];
      return *m_dirIndexes[searchDir];
    }
    epoch = state.indexEpoch;
  }
  // Build without the lock so other threads' lookups don't wait on disk I/O.
  auto index = buildDirIndex(state, m_generation, m_plan->searchDirs[searchDir], m_plan->baseDirs);
  {
    std::scoped_lock lock(state.mutex);
    if (state.generation == m_generation && state.indexEpoch == epoch) {
      state.dirIndexes.resize(state.plan->searchDirs.size());
      auto& shared = state.dirIndexes[searchDir];
      if (shared == nullptr) {
        shared = index;
      } else {
        index = shared;
      }
    }
  }
  m_dirIndexes[searchDir] = std::move(index);
  return *m_dirIndexes[searchDir];
}

bool IconResolver::dirHasIcon(std::size_t searchDir, const std::string& name, std::string_view extension) const {
  const IconSearchDir& dir = m_plan->searchDirs[searchDir];
  if (name.contains('/')) {
    return pathExists(std::format("{}{}{}", dir.path, name, extension));
  }
  const IconDirIndex& index = dirIndex(searchDir);
  bool listed = false;
  if (index.cache != nullptr) {
    const std::uint16_t flag = extension == kSvgExtension ? kCacheSvgFlag : kCachePngFlag;
    listed = index.cache->hasImage(name, index.cacheDirectory, flag);
  } else if (!index.entryHashes.empty()) {
    const std::string fileName = std::format("{}{}", name, extension);
    listed = std::ranges::binary_search(index.entryHashes, std::hash<std::string_view>{}(fileName));
  }
  // The index can be wrong (hash collision, broken symlink, outdated cache), so check the file itself.
  return listed && pathExists(std::format("{}{}{}", dir.path, name, extension));
}

std::string IconResolver::findIcon(const std::string& name, int targetSize) const {
  // Absolute path — use directly
  if (!name.empty() && name[0] == '/') {
    return pathExists(name) ? name : std::string{};
  }

  if (targetSize <= 0) {
    // Legacy behavior: search dirs are pre-sorted scalable-first then largest;
    // return the first match. Callers with no size budget keep this exactly.
    for (std::size_t i = 0; i < m_plan->searchDirs.size(); ++i) {
      const IconSearchDir& dir = m_plan->searchDirs[i];
      for (const std::string_view ext : {kSvgExtension, kPngExtension}) {
        if (dirHasIcon(i, name, ext)) {
          return std::format("{}{}{}", dir.path, name, ext);
        }
      }
    }
  } else {
    // Search dirs are grouped by theme; stop at the end of the first theme with
    // a match. Within it an SVG wins; among bitmaps, prefer the smallest theme
    // size that is still >= the requested size (gentle downscale); otherwise the
    // largest available (least upscaling). Unknown-size dirs are a last resort.
    std::string best;
    std::string_view theme;
    int bestSize = 0;
    bool bestIsUpscale = true;
    for (std::size_t i = 0; i < m_plan->searchDirs.size(); ++i) {
      const IconSearchDir& dir = m_plan->searchDirs[i];
      if (dir.theme != theme) {
        if (!best.empty()) {
          return best;
        }
        theme = dir.theme;
      }
      if (dirHasIcon(i, name, kSvgExtension)) {
        return std::format("{}{}{}", dir.path, name, kSvgExtension);
      }
      if (!dirHasIcon(i, name, kPngExtension)) {
        continue;
      }
      std::string png = std::format("{}{}{}", dir.path, name, kPngExtension);
      const int size = dir.size;
      const bool isUpscale = size < targetSize; // size 0 (unknown) counts as upscale
      bool better = false;
      if (best.empty()) {
        better = true;
      } else if (bestIsUpscale != isUpscale) {
        better = !isUpscale; // a downscale source always beats an upscale one
      } else if (isUpscale) {
        better = size > bestSize; // upscaling: the bigger the source the better
      } else {
        better = size < bestSize; // downscaling: the closer to target the better
      }
      if (better) {
        best = std::move(png);
        bestSize = size;
        bestIsUpscale = isUpscale;
      }
    }
    if (!best.empty()) {
      return best;
    }
  }

  // Fallback: unthemed icons at the top of each base dir, then pixmaps (XDG
  // LookupFallbackIcon order).
  for (const auto& dir : m_plan->baseDirs) {
    for (const char* ext : {".svg", ".png"}) {
      std::string path = std::format("{}/{}{}", dir, name, ext);
      if (pathExists(path)) {
        return path;
      }
    }
  }
  for (const auto& dir : m_plan->pixmapDirs) {
    for (const char* ext : {".svg", ".png"}) {
      std::string path = std::format("{}/{}{}", dir, name, ext);
      if (pathExists(path)) {
        return path;
      }
    }
  }

  return {};
}
