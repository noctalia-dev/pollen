#pragma once

#include "theme/community_template_cache.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

class ConfigService;
class HttpClient;

namespace pollen::desktop::theme {
  class CommunityTemplateService {
  public:
    CommunityTemplateService(HttpClient& http, const ConfigService& config, std::function<void()> changed);

    ipc::community::TemplateCatalog catalog(bool refresh);
    ipc::community::TemplateReview review(std::string_view id);
    void sync();
    // Also used for undo after removal, when the catalog may be unavailable.
    std::filesystem::path installed(std::string_view id) const;

  private:
    struct Entry;
    using Clock = std::chrono::steady_clock;
    ipc::community::State loadCatalog(bool refresh = false);
    void loadManifest(const std::shared_ptr<Entry>& entry);
    void install(const std::shared_ptr<Entry>& entry);
    bool selected(std::string_view id) const;

    HttpClient& m_http;
    const ConfigService& m_config;
    std::function<void()> m_changed;
    CommunityTemplateCache m_cache;
    std::map<std::string, std::shared_ptr<Entry>, std::less<>> m_entries;
    ipc::community::State m_state = ipc::community::State::Failed;
    Clock::time_point m_loadedAt;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
  };
} // namespace pollen::desktop::theme
