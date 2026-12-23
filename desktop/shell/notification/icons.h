#pragma once

#include "icons/icon_resolver.h"

#include <functional>
#include <string>
#include <unordered_set>

class HttpClient;

// Finds the image files behind notification icons, downloading remote ones into the icon cache.
class ToastIcons {
public:
  // `onDownloaded` runs when a remote icon that resolve() reported as missing is available.
  ToastIcons(HttpClient& httpClient, std::function<void()> onDownloaded);

  // Path of the icon named, linked or stored at `icon`; empty when there is none (yet).
  std::string resolve(const std::string& icon, int size);

private:
  HttpClient& m_httpClient;
  std::function<void()> m_onDownloaded;
  IconResolver m_resolver;
  std::unordered_set<std::string> m_pendingDownloads;
  std::unordered_set<std::string> m_failedDownloads;
};
