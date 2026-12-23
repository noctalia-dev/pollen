#pragma once

#include "pollen-desktop-ipc/community_palettes.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class HttpClient;

namespace pollen::desktop::theme {
  // Fetches the catalog when someone browses it, and palettes when they are chosen.
  class CommunityPaletteService {
  public:
    explicit CommunityPaletteService(HttpClient& http) : m_http(http) {}

    // Starts loading when there is no recent catalog.
    ipc::community::Catalog catalog();
    // Replaces the stored palette once the new file is known to load. Calls `done` on a later main loop iteration.
    void download(const std::string& name, std::function<void(bool success)> done);

  private:
    HttpClient& m_http;
    std::optional<ipc::community::Catalog> m_catalog;
    std::chrono::steady_clock::time_point m_loadedAt;
    bool m_loading = false;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
  };
} // namespace pollen::desktop::theme
