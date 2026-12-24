#include "theme/community_template_service.h"

#include "config/config_service.h"
#include "core/log.h"
#include "net/api.h"
#include "net/http_client.h"
#include "util/file_utils.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    namespace community = ipc::community;
    using community::State;
    constexpr Logger kLog("community-templates");
    constexpr auto kCatalogLifetime = std::chrono::hours(1);
    constexpr auto kFailureLifetime = std::chrono::seconds(2);
  } // namespace

  struct CommunityTemplateService::Entry {
    CommunityApp app;
    community::TemplateReview review;
    std::string manifest;
    Clock::time_point retryAfter;
    bool installing = false;
  };

  CommunityTemplateService::CommunityTemplateService(
      HttpClient& http, const ConfigService& config, std::function<void()> changed
  )
      : m_http(http), m_config(config), m_changed(std::move(changed)),
        m_cache(std::filesystem::path(FileUtils::stateDir()) / "community-templates") {}

  std::filesystem::path CommunityTemplateService::installed(std::string_view id) const { return m_cache.manifest(id); }

  State CommunityTemplateService::loadCatalog() {
    const auto& config = m_config.config();
    if (config.shell.offlineMode || !config.theme.templates.enableCommunityTemplates) {
      return State::Offline;
    }
    if (m_state == State::Loading
        || (m_loadedAt != Clock::time_point{}
            && Clock::now() - m_loadedAt < (m_state == State::Ready ? kCatalogLifetime : kFailureLifetime))) {
      return m_state;
    }
    m_state = State::Loading;
    HttpRequest request;
    request.url = std::format("{}/templates", kApiUrl);
    m_http.request(std::move(request), [this, alive = std::weak_ptr(m_alive)](const HttpResponse& response) {
      if (alive.expired()) {
        return;
      }
      m_loadedAt = Clock::now();
      m_state = State::Failed;
      if (!response.transportOk || response.status != 200) {
        kLog.warn("cannot load template catalog (http={})", response.status);
        return;
      }
      auto apps = parseCommunityTemplates(response.body);
      if (apps.empty()) {
        kLog.warn("empty or invalid template catalog");
        return;
      }
      // Downloads hold only weak references. Replacing a catalog invalidates its pending replies.
      m_entries.clear();
      for (auto& app : apps) {
        auto entry = std::make_shared<Entry>();
        entry->app = std::move(app);
        m_entries.emplace(entry->app.id, entry);
      }
      m_state = State::Ready;
      sync();
    });
    return m_state;
  }

  community::TemplateCatalog CommunityTemplateService::catalog() {
    community::TemplateCatalog result{.state = loadCatalog()};
    if (result.state == State::Ready) {
      result.templates.reserve(m_entries.size());
      for (const auto& [id, entry] : m_entries) {
        result.templates.push_back({id, entry->app.category});
      }
    }
    return result;
  }

  community::TemplateReview CommunityTemplateService::review(std::string_view id) {
    if (const auto state = loadCatalog(); state != State::Ready) {
      return {.state = state};
    }
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) {
      return {};
    }
    loadManifest(it->second);
    return it->second->review;
  }

  bool CommunityTemplateService::selected(std::string_view id) const {
    const auto& config = m_config.config();
    const auto& templates = config.theme.templates;
    return !config.shell.offlineMode
        && templates.enableCommunityTemplates
        && std::ranges::contains(templates.communityIds, id);
  }

  void CommunityTemplateService::sync() {
    const auto& ids = m_config.config().theme.templates.communityIds;
    if (ids.empty() || loadCatalog() != State::Ready) {
      return;
    }
    for (const auto& id : ids) {
      const auto it = m_entries.find(id);
      if (it == m_entries.end() || m_cache.current(it->second->app)) {
        continue;
      }
      loadManifest(it->second);
      install(it->second);
    }
  }

  void CommunityTemplateService::loadManifest(const std::shared_ptr<Entry>& entry) {
    if (entry->review.state != State::Failed || Clock::now() < entry->retryAfter) {
      return;
    }
    entry->review.state = State::Loading;
    HttpRequest request;
    request.url = communityFileUrl(entry->app.id, "template.toml");
    m_http.request(std::move(request), [this, weak = std::weak_ptr(entry)](HttpResponse response) {
      const auto item = weak.lock();
      if (!item) {
        return;
      }
      const auto& app = item->app;
      const auto manifest = std::ranges::find(app.files, "template.toml", &CommunityFile::name);
      item->review = {};
      if (response.transportOk
          && response.status == 200
          && manifest != app.files.end()
          && matchesCommunityFile(*manifest, response.body)) {
        item->review = reviewCommunityTemplate(app, response.body);
      }
      if (item->review.state != State::Ready) {
        item->retryAfter = Clock::now() + kFailureLifetime;
        kLog.warn("cannot load manifest for '{}' (http={})", app.id, response.status);
        return;
      }
      if (!item->review.unsupported.empty()) {
        kLog.info("template '{}' requires {}", app.id, item->review.unsupported);
        return;
      }
      item->manifest = std::move(response.body);
      if (selected(app.id) && !m_cache.current(app)) {
        install(item);
      }
    });
  }

  void CommunityTemplateService::install(const std::shared_ptr<Entry>& entry) {
    if (entry->installing || entry->manifest.empty() || Clock::now() < entry->retryAfter) {
      return;
    }
    entry->installing = true;
    struct Download {
      std::map<std::string, std::string> files;
      std::size_t pending;
    };
    auto download = std::make_shared<Download>();
    download->files.emplace("template.toml", entry->manifest);
    download->pending = entry->app.files.size() - 1;
    for (const auto& file : entry->app.files) {
      if (file.name == "template.toml") {
        continue;
      }
      HttpRequest request;
      request.url = communityFileUrl(entry->app.id, file.name);
      m_http.request(
          std::move(request), [this, weak = std::weak_ptr(entry), download, name = file.name](HttpResponse response) {
            const auto item = weak.lock();
            if (!item) {
              return;
            }
            if (response.transportOk && response.status == 200) {
              download->files.emplace(name, std::move(response.body));
            }
            if (--download->pending != 0) {
              return;
            }
            item->installing = false;
            if (!selected(item->app.id)) {
              return;
            }
            if (!m_cache.install(item->app, download->files)) {
              item->retryAfter = Clock::now() + kFailureLifetime;
              kLog.warn("cannot install community template '{}'", item->app.id);
              return;
            }
            m_changed();
          }
      );
    }
  }
} // namespace pollen::desktop::theme
