#include "shell/notification/icons.h"

#include "app/xdg_paths.h"
#include "core/log.h"
#include "net/http_client.h"

#include <filesystem>
#include <utility>

namespace {
  constexpr Logger kLog("notification");
} // namespace

ToastIcons::ToastIcons(HttpClient& httpClient, std::function<void()> onDownloaded)
    : m_httpClient(httpClient), m_onDownloaded(std::move(onDownloaded)) {}

std::string ToastIcons::resolve(const std::string& icon, int size) {
  return m_resolver.resolveImage(icon, size, xdg_paths::notificationIconCacheDir(), [&](const auto& cached) {
    if (m_pendingDownloads.contains(icon) || m_failedDownloads.contains(icon)) {
      return;
    }
    std::error_code ec;
    std::filesystem::create_directories(cached.parent_path(), ec);
    if (ec) {
      kLog.warn("notification toast: could not create icon cache directory: {}", ec.message());
      return;
    }
    m_pendingDownloads.insert(icon);
    m_httpClient.download(icon, cached, [this, icon](bool success) {
      m_pendingDownloads.erase(icon);
      if (!success) {
        kLog.warn("notification toast: remote icon download failed url='{}'", icon);
        m_failedDownloads.insert(icon);
        return;
      }
      m_onDownloaded();
    });
  });
}
