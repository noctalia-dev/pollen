#include "icons/app_identity.h"
#include "icons/icon_resolver.h"
#include "util/uri.h"

#include <system_error>
#include <unistd.h>

namespace fs = std::filesystem;

std::string IconResolver::resolveAppOrIconName(const std::string& key, int targetSize) {
  if (key.empty() || key.contains('\0')) {
    return {};
  }
  if (key.starts_with('/')) {
    return resolve(key, targetSize);
  }
  const auto entries = desktopEntriesSnapshot();
  if (const auto entry = app_identity::findDesktopEntryExact(key, *entries)) {
    if (const auto& path = resolve(entry->icon, targetSize); !path.empty()) {
      return path;
    }
  }
  // An explicit theme key such as vscode-insiders beats a fuzzy match for VSCode.
  if (const auto& path = resolve(key, targetSize); !path.empty()) {
    return path;
  }
  if (const auto entry = app_identity::findDesktopEntry(key, *entries)) {
    return resolve(entry->icon, targetSize);
  }
  return {};
}

std::string IconResolver::resolveImage(
    std::string_view source, int targetSize, const std::optional<fs::path>& cacheDir,
    const std::function<void(const fs::path&)>& requestDownload
) {
  if (uri::isRemoteUrl(source)) {
    if (!cacheDir) {
      return {};
    }
    const auto cached = *cacheDir / (std::to_string(std::hash<std::string_view>{}(source)) + ".img");
    std::error_code ec;
    if (fs::is_regular_file(cached, ec) && fs::file_size(cached, ec) > 0 && !ec) {
      return cached.string();
    }
    if (requestDownload) {
      requestDownload(cached);
    }
    return {};
  }

  const auto local = uri::normalizeFileUrl(source);
  if (local.empty() || local.contains('\0')) {
    return {};
  }
  if (local.starts_with('/')) {
    std::error_code ec;
    return fs::is_regular_file(local, ec) && access(local.c_str(), R_OK) == 0 ? local : std::string{};
  }
  return local.contains('/') ? std::string{} : resolve(local, targetSize);
}
