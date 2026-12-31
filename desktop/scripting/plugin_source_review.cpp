#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/community_plugins_json.h"
#include "scripting/plugin_browser.h"
#include "scripting/plugin_git.h"
#include "scripting/plugin_manager.h"
#include "scripting/plugin_registry.h"
#include "scripting/plugin_source_locks.h"
#include "scripting/plugin_source_paths.h"
#include "scripting/script_io_pool.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <glib.h>
#include <set>
#include <utility>

namespace scripting {
  namespace ipc = pollen::desktop::ipc;
  namespace wire = ipc::community;
  namespace fs = std::filesystem;
  using nlohmann::json;
  using wire::State;

  namespace {
    constexpr Logger kLog("plugins");

    bool validUrl(const std::string& url) {
      if (url.find_first_of(" \\") != std::string::npos) {
        return false;
      }
      std::unique_ptr<GUri, decltype(&g_uri_unref)> uri(
          g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr), g_uri_unref
      );
      return uri
          && g_str_equal(g_uri_get_scheme(uri.get()), "https")
          && g_uri_get_host(uri.get())
          && *g_uri_get_host(uri.get())
          && !g_uri_get_userinfo(uri.get())
          && !g_uri_get_query(uri.get())
          && !g_uri_get_fragment(uri.get())
          && std::string_view(g_uri_get_path(uri.get())).find_first_not_of('/') != std::string_view::npos;
    }

    bool vacant(const PluginSourceConfig& source) {
      for (const auto& root : {plugin_paths::sourceStorageRoot(source), plugin_paths::gitMaterializedRoot(source)}) {
        std::error_code ec;
        if (root.empty() || fs::symlink_status(root, ec).type() != fs::file_type::not_found) {
          return false;
        }
      }
      return true;
    }

    CatalogResult previewGit(const PluginSourceConfig& source) {
      const auto base = FileUtils::stateDir();
      std::error_code ec;
      if (base.empty()) {
        return {};
      }
      fs::create_directories(base, ec);
      auto pattern = base + "/.plugin-preview-XXXXXX";
      if (ec || !::mkdtemp(pattern.data())) {
        return {};
      }
      struct Temporary {
        fs::path root;
        ~Temporary() {
          if (!plugin_paths::removeTreeUnder(root, root.parent_path())) {
            kLog.warn("cannot clear temporary plugin source preview");
          }
        }
      } temp{pattern};
      const auto repo = temp.root / "repo";
      if (!plugin_git::cloneBlobless(source.location, repo)) {
        return {};
      }
      const auto head = plugin_git::headRevision(repo);
      if (!head || head.out.empty()) {
        return {};
      }
      const auto shown = plugin_git::showFile(repo, "catalog.toml", head.out);
      if (!shown) {
        return {};
      }
      CatalogResult result;
      result.entries = parseCatalogToml(shown.out, head.out, &result.ok);
      return result;
    }

    bool detachStorage(const PluginSourceConfig& source) {
      plugin_source_locks::retire(source.name);
      std::vector<fs::path> detached;
      bool ok = true;
      for (const auto& root : {plugin_paths::sourceStorageRoot(source), plugin_paths::gitMaterializedRoot(source)}) {
        if (root.empty()) {
          continue;
        }
        const auto trash = root.parent_path() / (".removed-" + StringUtils::generateUuid());
        std::error_code ec;
        fs::rename(root, trash, ec);
        if (!ec) {
          detached.push_back(trash);
        } else if (ec != std::errc::no_such_file_or_directory) {
          ok = false;
        }
      }
      // The source name is reusable as soon as the lock is released. Never delete by name later.
      if (!detached.empty() && !ScriptIoPool::instance().post([paths = std::move(detached)] {
            for (const auto& path : paths) {
              if (!plugin_paths::removeTreeUnder(path, path.parent_path())) {
                kLog.warn("cannot clear detached plugin source storage");
              }
            }
          })) {
        return false;
      }
      return ok;
    }

    using Owners = std::map<std::string, fs::path>;
    Owners activeOwners(const std::vector<std::string>& enabled) {
      Owners owners;
      for (const auto& id : enabled) {
        if (auto dir = PluginRegistry::instance().findPluginDir(id)) {
          owners.emplace(id, std::move(*dir));
        }
      }
      return owners;
    }
  } // namespace

  struct PluginBrowser::SourceReview {
    PluginSourceConfig source;
    bool adding;
    bool offline;
    std::vector<PluginSourceConfig> sources;
    std::vector<std::string> enabled;
    Owners owners;
    wire::SourceReview result;

    bool current(const Config& config) const {
      return sources == config.plugins.sources
          && enabled == config.plugins.enabled
          && offline == config.shell.offlineMode
          && (adding || owners == activeOwners(enabled));
    }

    wire::SourceReview discover() const {
      wire::SourceReview out{.state = State::Ready, .reviewId = result.reviewId};
      auto candidate = adding && source.kind == PluginSourceKind::Git ? previewGit(source)
                                                                      : discoverCatalog(source, CatalogAccess::Review);
      if (adding && !candidate.ok) {
        out.state = State::Failed;
        out.error = wire::kSourceUnavailable;
        return out;
      }
      std::set<std::string> ids;
      for (auto& entry : candidate.entries) {
        ids.insert(std::move(entry.id));
      }
      if (adding) {
        std::set<std::string> conflicts;
        const auto compare = [&](const PluginSourceConfig& other) {
          for (auto& entry : discoverCatalog(other, CatalogAccess::Review).entries) {
            if (ids.contains(entry.id)) {
              conflicts.insert(std::move(entry.id));
            }
          }
        };
        if (!ids.empty()) {
          for (const auto& other : sources) {
            if (other.enabled) {
              compare(other);
            }
          }
          if (const auto local = plugin_paths::localSourceRoot(); !local.empty()) {
            compare({.kind = PluginSourceKind::Path, .name = "local", .location = local.string()});
          }
        }
        out.conflicts.assign(conflicts.begin(), conflicts.end());
      }
      const auto root = plugin_paths::registryRoot(source);
      for (const auto& id : enabled) {
        const auto owner = owners.find(id);
        if (owner != owners.end()) {
          // The registry scans direct children only. A nested source may own this ID.
          if (!source.enabled
              || root.empty()
              || (root / owner->second.filename()).lexically_normal() != owner->second.lexically_normal()) {
            continue;
          }
          ids.insert(id);
        }
        if (ids.contains(id)) {
          out.affected.push_back(id);
        }
      }
      std::ranges::sort(out.affected);
      out.affected.erase(std::ranges::unique(out.affected).begin(), out.affected.end());
      out.ids.assign(ids.begin(), ids.end());
      return out;
    }

    IpcService::Result commit(ConfigService& config) {
      auto lock = plugin_source_locks::tryAcquire(source.name);
      if (!lock) {
        return std::unexpected(wire::kPluginBusy);
      }
      if (!current(config.config())) {
        return std::unexpected(wire::kSourceChanged);
      }
      json set;
      if (adding) {
        std::error_code ec;
        if (!vacant(source)
            || (source.kind == PluginSourceKind::Path && !fs::is_directory(plugin_paths::registryRoot(source), ec))) {
          return std::unexpected(wire::kSourceChanged);
        }
        sources.push_back(source);
      } else {
        std::erase(sources, source);
        if (!result.affected.empty()) {
          std::erase_if(enabled, [&](const auto& id) { return std::ranges::binary_search(result.affected, id); });
          set["plugins.enabled"] = enabled;
        }
      }
      auto& rows = set["plugins.source"] = json::array();
      for (const auto& row : sources) {
        rows.push_back(
            wire::PluginSource{
                row.name, std::string(enumToKey(kPluginSourceKinds, row.kind)), row.location, row.enabled
            }
        );
      }
      if (!config.applyOverridesJson(set, nullptr, false)
          || config.config().plugins.sources != sources
          || config.config().plugins.enabled != enabled) {
        return std::unexpected(wire::kSourceSaveFailed);
      }
      if (!adding && source.kind == PluginSourceKind::Git && !detachStorage(source)) {
        return std::unexpected(wire::kSourceCleanupFailed);
      }
      return true;
    }
  };

  void PluginBrowser::registerSourceIpc(IpcService& service) {
    service.bindRequest(ipc::cmd::pluginSourcePreview, [this](const json& request) -> IpcService::Result {
      wire::PluginSource input;
      std::string action, id;
      try {
        request.at(wire::kSourceAction).get_to(action);
        request.at(wire::kSourceRecord).get_to(input);
        request.at(wire::kSourceReviewId).get_to(id);
      } catch (const json::exception&) {
        return std::unexpected(wire::kInvalidSource);
      }
      const bool adding = action == wire::kSourceAdd;
      const auto kind = enumFromKey(kPluginSourceKinds, input.kind);
      if ((!adding && action != wire::kSourceRemove)
          || !kind
          || request.size() != 4
          || request.at(wire::kSourceRecord).size() != 4) {
        return std::unexpected(wire::kInvalidSource);
      }
      if (adding) {
        input.name = StringUtils::trim(input.name);
        input.location = StringUtils::trim(input.location);
      }
      PluginSourceConfig source{*kind, std::move(input.name), std::move(input.location), input.enabled};
      const auto& config = m_config.config();
      if (m_manager.activationPending()) {
        return std::unexpected(wire::kPluginBusy);
      }
      if (!id.empty()) {
        if (!m_review
            || id != m_review->result.reviewId
            || m_review->adding != adding
            || source != m_review->source
            || !m_review->current(config)) {
          return std::unexpected(wire::kSourceChanged);
        }
        return json(m_review->result);
      }
      m_review.reset();
      // A broken location must not prevent removing an exact, configured source.
      if (!isValidPluginSourceName(source.name)
          || (adding && (source.location.empty() || std::ranges::any_of(source.location, [](unsigned char c) {
                           return c < 32 || c == 127;
                         })))) {
        return std::unexpected(wire::kInvalidSource);
      }
      const auto& sources = config.plugins.sources;
      if (adding) {
        if (isDefaultPluginSourceName(source.name) || std::ranges::any_of(sources, [&](const auto& existing) {
              return source.name == existing.name
                  || (source.kind == existing.kind && source.location == existing.location);
            })) {
          return std::unexpected(wire::kDuplicateSource);
        }
        if (!source.enabled
            || (source.kind == PluginSourceKind::Git
                    ? !validUrl(source.location)
                    : (!source.location.starts_with('/') && !source.location.starts_with("~/"))
                        || !FileUtils::expandUserPath(source.location).is_absolute())) {
          return std::unexpected(wire::kInvalidSource);
        }
        if (source.kind == PluginSourceKind::Git && config.shell.offlineMode) {
          return std::unexpected(wire::kSourceOffline);
        }
        if (!vacant(source)) {
          return std::unexpected(wire::kDuplicateSource);
        }
      } else {
        if (isDefaultPluginSourceName(source.name)) {
          return std::unexpected(wire::kInvalidSource);
        }
        if (!std::ranges::contains(sources, source)) {
          return std::unexpected(wire::kSourceChanged);
        }
      }
      auto next = std::make_shared<SourceReview>();
      next->source = std::move(source);
      next->adding = adding;
      next->offline = config.shell.offlineMode;
      next->sources = sources;
      next->enabled = config.plugins.enabled;
      if (!adding) {
        next->owners = activeOwners(next->enabled);
      }
      next->result.reviewId = StringUtils::generateUuid();
      m_review = next;
      if (!ScriptIoPool::instance().post([next] {
            auto result = next->discover();
            DeferredCall::callLater([target = std::weak_ptr(next), result = std::move(result)] mutable {
              if (auto review = target.lock()) {
                review->result = std::move(result);
              }
            });
          })) {
        next->result.state = State::Failed;
        next->result.error = wire::kPluginBusy;
      }
      return json(next->result);
    });
    service.bindRequest(ipc::cmd::pluginSourceCommit, [this](const json& request) -> IpcService::Result {
      const auto id = request.find(wire::kSourceReviewId);
      if (request.size() != 2
          || id == request.end()
          || !id->is_string()
          || *id == "") { // NOLINT(readability-container-size-empty): empty() is false for a JSON string.
        return std::unexpected(wire::kInvalidSource);
      }
      if (!m_review || *id != m_review->result.reviewId || m_review->result.state != State::Ready) {
        return std::unexpected(wire::kSourceChanged);
      }
      auto review = std::move(m_review);
      if (m_manager.activationPending()) {
        return std::unexpected(wire::kPluginBusy);
      }
      auto result = review->commit(m_config);
      if (result || result.error() == wire::kSourceCleanupFailed) {
        invalidate();
      }
      return result;
    });
  }
} // namespace scripting
