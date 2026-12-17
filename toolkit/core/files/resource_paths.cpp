#include "core/files/resource_paths.h"

#include "core/application_identity.h"
#include "core/log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>

namespace paths {

  namespace {

    constexpr Logger kLog("paths");
    std::optional<AssetRoots> gAssetRoots;
    std::atomic_bool gAssetLookupStarted = false;

    std::filesystem::path installedDataRoot() {
      const std::filesystem::path datadir(POLLEN_TOOLKIT_INSTALL_DATADIR);
      return datadir.is_absolute() ? datadir : std::filesystem::path(POLLEN_TOOLKIT_INSTALL_PREFIX) / datadir;
    }

    std::filesystem::path installedAssetsRoot() { return installedDataRoot() / applicationIdentity().name / "assets"; }

    bool isAssetRoot(const std::filesystem::path& root) {
      if (root.empty()) {
        return false;
      }

      std::error_code ec;
      return std::filesystem::exists(root / "translations" / "en.json", ec);
    }

    std::optional<std::filesystem::path> executablePath() {
      std::array<char, 4096> buffer{};
      const ssize_t count = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
      if (count <= 0 || static_cast<std::size_t>(count) >= buffer.size() - 1) {
        return std::nullopt;
      }

      buffer[static_cast<std::size_t>(count)] = '\0';
      return std::filesystem::path(buffer.data());
    }

    void appendUnique(std::vector<std::filesystem::path>& candidates, const std::filesystem::path& candidate) {
      if (candidate.empty()) {
        return;
      }
      if (!std::ranges::contains(candidates, candidate)) {
        candidates.push_back(candidate);
      }
    }

    std::vector<std::filesystem::path> assetCandidates() {
      std::vector<std::filesystem::path> candidates;

      const std::string envName = applicationEnvVar("APP_ASSETS_DIR");
      if (const char* env = std::getenv(envName.c_str()); env != nullptr && env[0] != '\0') {
        const std::filesystem::path overridePath(env);
        if (isAssetRoot(overridePath)) {
          candidates.push_back(overridePath);
          return candidates;
        }
        kLog.warn("{} is not a valid asset bundle: {}", envName, overridePath.string());
      }

      if (auto exe = executablePath()) {
        const std::filesystem::path exeDir = exe->parent_path();
        appendUnique(candidates, exeDir / "assets");
        appendUnique(candidates, exeDir.parent_path() / "assets");

        const std::filesystem::path datadir(POLLEN_TOOLKIT_INSTALL_DATADIR);
        const std::string& name = applicationIdentity().name;
        if (!datadir.empty() && !datadir.is_absolute()) {
          appendUnique(candidates, exeDir.parent_path() / datadir / name / "assets");
        }
        appendUnique(candidates, exeDir.parent_path() / "share" / name / "assets");
      }

      appendUnique(candidates, installedAssetsRoot());
      return candidates;
    }

    std::filesystem::path resolveAssetsRoot() {
      for (const auto& candidate : assetCandidates()) {
        if (isAssetRoot(candidate)) {
          kLog.debug("using assets from {}", candidate.string());
          return candidate;
        }
      }

      const std::filesystem::path fallback = installedAssetsRoot();
      kLog.warn("could not locate a valid asset bundle; defaulting to {}", fallback.string());
      return fallback;
    }

    bool isLibraryAssetRoot(const std::filesystem::path& root) {
      std::error_code ec;
      return !root.empty()
          && std::filesystem::is_regular_file(root / "fonts" / "pollen-tabler.ttf", ec)
          && std::filesystem::is_regular_file(root / "fonts" / "pollen-tabler.json", ec);
    }

    std::filesystem::path resolveLibraryAssetsRoot() {
      if (const char* env = std::getenv("POLLEN_TOOLKIT_ASSETS_DIR"); env != nullptr && env[0] != '\0') {
        const std::filesystem::path overridePath(env);
        if (isLibraryAssetRoot(overridePath)) {
          kLog.debug("using toolkit assets from {}", overridePath.string());
          return overridePath;
        }
        kLog.warn("POLLEN_TOOLKIT_ASSETS_DIR is not a valid toolkit asset directory: {}", overridePath.string());
      }

      if (auto exe = executablePath()) {
        const auto buildAssets = exe->parent_path().parent_path() / "toolkit" / "assets";
        if (isLibraryAssetRoot(buildAssets)) {
          kLog.debug("using toolkit assets from {}", buildAssets.string());
          return buildAssets;
        }
      }

      const std::filesystem::path installed = installedDataRoot() / "pollen-toolkit";
      if (isLibraryAssetRoot(installed)) {
        kLog.debug("using toolkit assets from {}", installed.string());
        return installed;
      }
      throw std::runtime_error(
          "could not locate toolkit assets in "
          + installed.string()
          + ": fonts/pollen-tabler.ttf and fonts/pollen-tabler.json are required"
      );
    }

  } // namespace

  void setAssetRoots(AssetRoots roots) {
    if (gAssetRoots || gAssetLookupStarted.load()) {
      throw std::logic_error("asset roots must be configured once before any asset lookup");
    }

    std::error_code ec;
    if (roots.application.empty() || !std::filesystem::is_directory(roots.application, ec)) {
      throw std::runtime_error("invalid application asset directory: " + roots.application.string());
    }
    if (!isLibraryAssetRoot(roots.library)) {
      throw std::runtime_error(
          "invalid library asset directory (glyph font and metadata required): " + roots.library.string()
      );
    }
    roots.application = std::filesystem::absolute(roots.application);
    roots.library = std::filesystem::absolute(roots.library);
    gAssetRoots = std::move(roots);
  }

  const std::filesystem::path& libraryAssetsRoot() {
    gAssetLookupStarted = true;
    if (gAssetRoots) {
      return gAssetRoots->library;
    }
    static const std::filesystem::path s_root = resolveLibraryAssetsRoot();
    return s_root;
  }

  std::filesystem::path libraryAssetPath(std::string_view relativePath) {
    return libraryAssetsRoot() / std::filesystem::path(std::string(relativePath));
  }

  const std::filesystem::path& assetsRoot() {
    gAssetLookupStarted = true;
    if (gAssetRoots) {
      return gAssetRoots->application;
    }
    static const std::filesystem::path s_root = resolveAssetsRoot();
    return s_root;
  }

  std::filesystem::path assetPath(std::string_view relativePath) {
    return assetsRoot() / std::filesystem::path(std::string(relativePath));
  }

} // namespace paths
