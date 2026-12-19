#include "backends/desktop/store.h"

#include "catalog/catalog.h"
#include "model/model.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace pollen::desktop {

  namespace {
    struct SyncedKey {
      std::string_view key;
      bool percent = false;
    };

    constexpr std::array<SyncedKey, 10> kSyncedKeys = {{
        {"theme.builtin", false},
        {"theme.pure_black_dark", false},
        {"theme.templates.enable_builtin_templates", false},
        {"shell.font_family", false},
        {"shell.corner_radius_scale", true},
        {"accessibility.font_scale", true},
        {"wallpaper.enabled", false},
        {"wallpaper.automation.enabled", false},
        {"wallpaper.automation.interval_seconds", false},
        {"wallpaper.transition_duration", false},
    }};

    const SyncedKey* findSyncedKey(std::string_view key) {
      const auto it = std::ranges::find(kSyncedKeys, key, &SyncedKey::key);
      return it == kSyncedKeys.end() ? nullptr : &(*it);
    }

    const nlohmann::json* lookupPath(const nlohmann::json& root, std::string_view dotted) {
      const nlohmann::json* cur = &root;
      std::size_t pos = 0;
      while (pos < dotted.size()) {
        if (!cur->is_object()) {
          return nullptr;
        }
        const auto dot = dotted.find('.', pos);
        const auto part = std::string(dotted.substr(pos, dot == std::string_view::npos ? dot : dot - pos));
        const auto it = cur->find(part);
        if (it == cur->end()) {
          return nullptr;
        }
        cur = &(*it);
        if (dot == std::string_view::npos) {
          break;
        }
        pos = dot + 1;
      }
      return cur;
    }

    nlohmann::json valueToJson(const Value& value, const SyncedKey& spec) {
      if (const auto* b = std::get_if<bool>(&value)) {
        return *b;
      }
      if (const auto* s = std::get_if<std::string>(&value)) {
        return *s;
      }
      if (const auto* n = std::get_if<int>(&value)) {
        return spec.percent ? nlohmann::json(static_cast<double>(*n) / 100.0) : nlohmann::json(*n);
      }
      return nullptr;
    }

    bool matchesJson(const nlohmann::json& lhs, const nlohmann::json& rhs, const SyncedKey& spec) {
      if (spec.percent && lhs.is_number() && rhs.is_number()) {
        return std::abs(lhs.get<double>() - rhs.get<double>()) < 1e-6;
      }
      return lhs == rhs;
    }
  } // namespace

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  ipc::Deadline Store::deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

  bool Store::isSyncedKey(std::string_view key) { return findSyncedKey(key) != nullptr; }

  bool Store::hasSyncedKeysForPage(std::string_view pageId) {
    return std::ranges::any_of(kSyncedKeys, [pageId](const SyncedKey& spec) {
      return setting(spec.key).page == pageId;
    });
  }

  std::expected<nlohmann::json, std::string> Store::dump() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configDump(m_socket, deadline());
  }

  std::expected<nlohmann::json, std::string>
  Store::applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll) const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configOverrides(m_socket, set, unset, unsetAll, deadline());
  }

  std::expected<std::vector<std::string>, std::string> Store::paletteNames() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    auto reply = ipc::palettes(m_socket, deadline());
    if (!reply) {
      return std::unexpected(reply.error());
    }
    std::vector<std::string> names;
    names.reserve(reply->size());
    for (const auto& entry : *reply) {
      if (entry.is_object() && entry.contains("name") && entry["name"].is_string()) {
        names.push_back(entry["name"].get<std::string>());
      }
    }
    return names;
  }

  std::expected<nlohmann::json, std::string> Store::templates() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::templates(m_socket, deadline());
  }

  std::expected<void, std::string> Store::hydrate(Model& model, const nlohmann::json& reply) {
    const auto effectiveIt = reply.find("effective");
    if (effectiveIt == reply.end() || !effectiveIt->is_object()) {
      return std::unexpected("config reply missing 'effective' object");
    }
    if (const auto baseIt = reply.find("base"); baseIt != reply.end() && baseIt->is_object()) {
      m_base = *baseIt;
    }
    m_overridden.clear();
    const auto overridesIt = reply.find("overrides");
    for (const auto& spec : kSyncedKeys) {
      if (overridesIt != reply.end() && lookupPath(*overridesIt, spec.key) != nullptr) {
        m_overridden.emplace(spec.key);
      }
      const auto* val = lookupPath(*effectiveIt, spec.key);
      if (val == nullptr) {
        continue;
      }
      const Setting& field = setting(spec.key);
      if (val->is_string()) {
        model.set(field, val->get<std::string>());
      } else if (val->is_boolean()) {
        model.set(field, val->get<bool>());
      } else if (spec.percent && val->is_number()) {
        model.set(field, static_cast<int>(std::lround(val->get<double>() * 100.0)));
      } else if (val->is_number_integer()) {
        model.set(field, val->get<int>());
      }
    }
    return {};
  }

  std::expected<void, std::string> Store::load(Model& model) {
    auto dumped = dump();
    if (!dumped) {
      return std::unexpected(dumped.error());
    }
    return hydrate(model, *dumped);
  }

  std::expected<void, std::string> Store::save(const Model& model, std::string_view key) {
    const SyncedKey* spec = findSyncedKey(key);
    if (spec == nullptr) {
      return {};
    }
    const Setting& field = setting(key);
    const auto encoded = valueToJson(model.get(field), *spec);
    if (encoded.is_null()) {
      return std::unexpected("unsupported setting value type for " + std::string(key));
    }
    const auto* baseVal = lookupPath(m_base, key);
    const bool matchesBase = baseVal != nullptr && matchesJson(*baseVal, encoded, *spec);
    if (matchesBase) {
      if (!m_overridden.contains(key)) {
        return {};
      }
      auto res = applyOverrides(nlohmann::json(), nlohmann::json::array({std::string(key)}), false);
      if (!res) {
        return std::unexpected(res.error());
      }
      m_overridden.erase(m_overridden.find(key));
      return {};
    }
    auto res = applyOverrides(nlohmann::json{{std::string(key), encoded}}, nlohmann::json(), false);
    if (!res) {
      return std::unexpected(res.error());
    }
    m_overridden.emplace(key);
    return {};
  }

  std::expected<void, std::string> Store::resetPage(Model& model, std::string_view pageId) {
    nlohmann::json unset = nlohmann::json::array();
    for (const auto& spec : kSyncedKeys) {
      if (setting(spec.key).page == pageId) {
        unset.push_back(std::string(spec.key));
      }
    }
    if (unset.empty()) {
      return {};
    }
    auto res = applyOverrides(nlohmann::json(), unset, false);
    if (!res) {
      return std::unexpected(res.error());
    }
    return hydrate(model, *res);
  }

} // namespace pollen::desktop
