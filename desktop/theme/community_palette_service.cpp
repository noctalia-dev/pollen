#include "theme/community_palette_service.h"

#include "core/log.h"
#include "net/api.h"
#include "net/http_client.h"
#include "theme/community_palettes.h"
#include "theme/fixed_palette_json.h"
#include "util/string_utils.h"

#include <filesystem>
#include <format>
#include <system_error>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    using Clock = std::chrono::steady_clock;
    namespace community = ipc::community;

    constexpr auto kLog = Logger("community-palettes");
    constexpr auto kCatalogLifetime = std::chrono::hours(1);
    // Long enough for the client waiting on the catalog to see the failure, short enough to retry on reopening.
    constexpr auto kFailureLifetime = std::chrono::seconds(2);
  } // namespace

  const community::Catalog& CommunityPaletteService::catalog() {
    if (m_catalog) {
      if (m_catalog->state == community::State::Loading) {
        return *m_catalog;
      }
      const bool ready = m_catalog->state == community::State::Ready;
      if (Clock::now() - m_loadedAt < (ready ? Clock::duration(kCatalogLifetime) : Clock::duration(kFailureLifetime))) {
        return *m_catalog;
      }
    }
    m_catalog = community::Catalog{.state = community::State::Loading, .palettes = {}};
    HttpRequest request;
    // The version names the newest format this build reads. The service may answer with an older one.
    request.url = std::format("{}/palettes?version={}", kApiUrl, kPaletteFormatVersion);
    m_http.request(std::move(request), [this, alive = std::weak_ptr(m_alive)](const HttpResponse& response) {
      if (alive.expired()) {
        return;
      }
      m_loadedAt = Clock::now();
      auto& catalog = m_catalog.emplace();
      if (response.transportOk && response.status == 200) {
        catalog.palettes = parseCommunityCatalog(response.body);
      }
      if (catalog.palettes.empty()) {
        kLog.warn("cannot load the catalog (http={})", response.status);
      } else {
        catalog.state = community::State::Ready;
      }
      if (m_loaded) {
        m_loaded();
      }
    });
    return *m_catalog;
  }

  void CommunityPaletteService::download(const std::string& name, std::function<void(bool success)> done) {
    const auto path = communityPalettePath(name);
    auto staged = path;
    staged += ".new";
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
      kLog.warn("cannot create {}: {}", path.parent_path().string(), ec.message());
    }
    m_http.download(
        std::format("{}/palette/{}?version={}", kApiUrl, StringUtils::urlEncode(name), kPaletteFormatVersion), staged,
        [name, path, staged, done = std::move(done)](bool success) {
          std::error_code error;
          if (success && !parsePaletteFile(staged)) {
            kLog.warn("downloaded palette '{}' is not valid", name);
            std::filesystem::remove(staged, error);
            success = false;
          }
          if (success) {
            std::filesystem::rename(staged, path, error);
            if (error) {
              kLog.warn("cannot store palette '{}': {}", name, error.message());
              success = false;
            }
          }
          done(success);
        }
    );
  }
} // namespace pollen::desktop::theme
