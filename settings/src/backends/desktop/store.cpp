#include "backends/desktop/store.h"

#include "catalog/catalog.h"
#include "model/model.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace pollen::desktop {

  namespace {
    std::optional<std::string_view> toWireToken(std::string_view ui, const DesktopCodec& codec) {
      for (const auto& [label, wire] : codec.tokens) {
        if (label == ui) {
          return wire;
        }
      }
      return std::nullopt;
    }

    std::optional<std::string_view> fromWireToken(std::string_view wire, const DesktopCodec& codec) {
      for (const auto& [label, w] : codec.tokens) {
        if (w == wire) {
          return label;
        }
      }
      return std::nullopt;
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

    nlohmann::json valueToJson(const Value& value, const DesktopCodec& codec) {
      if (const auto* b = std::get_if<bool>(&value)) {
        return *b;
      }
      if (const auto* s = std::get_if<std::string>(&value)) {
        if (codec.stringInt) {
          try {
            std::size_t idx = 0;
            const int parsed = std::stoi(*s, &idx);
            if (idx == s->size()) {
              return parsed;
            }
          } catch (...) {
          }
          return nullptr;
        }
        if (!codec.tokens.empty()) {
          if (const auto wire = toWireToken(*s, codec)) {
            return std::string(*wire);
          }
          return nullptr;
        }
        return *s;
      }
      if (const auto* n = std::get_if<int>(&value)) {
        return codec.percent ? nlohmann::json(static_cast<double>(*n) / 100.0) : nlohmann::json(*n);
      }
      return nullptr;
    }

    bool matchesJson(const nlohmann::json& lhs, const nlohmann::json& rhs) {
      if (lhs.is_number() && rhs.is_number()) {
        return std::abs(lhs.get<double>() - rhs.get<double>()) < 1e-6;
      }
      return lhs == rhs;
    }

    std::optional<int> boundedInt(double value, const Setting& field) {
      if (!std::isfinite(value)) {
        return std::nullopt;
      }
      const double clamped =
          std::clamp(std::round(value), static_cast<double>(field.minimum), static_cast<double>(field.maximum));
      return static_cast<int>(clamped);
    }
  } // namespace

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::availableSocketPath() : std::move(socket)) {}

  ipc::Deadline Store::deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

  bool Store::isSyncedKey(std::string_view key) { return setting(key).desktop.synced; }

  bool Store::hasSyncedKeysForPage(std::string_view pageId) {
    return std::ranges::any_of(settings(), [pageId](const Setting& field) {
      return field.page == pageId && field.desktop.synced;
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
      if (const auto it = entry.find("name"); it != entry.end() && it->is_string()) {
        names.push_back(it->get<std::string>());
      }
    }
    return names;
  }

  std::expected<void, std::string> Store::hydrate(Model& model, const nlohmann::json& reply) {
    const auto baseIt = reply.find("base");
    const auto overridesIt = reply.find("overrides");
    const auto effectiveIt = reply.find("effective");
    if (effectiveIt == reply.end() || !effectiveIt->is_object()) {
      return std::unexpected("pollen-desktop config-dump missing effective object");
    }
    m_base = (baseIt != reply.end() && baseIt->is_object()) ? *baseIt : nlohmann::json::object();
    m_overridden.clear();
    for (const Setting& field : settings()) {
      if (!field.desktop.synced) {
        continue;
      }
      if (overridesIt != reply.end() && lookupPath(*overridesIt, field.id) != nullptr) {
        m_overridden.emplace(field.id);
      }
      const auto* val = lookupPath(*effectiveIt, field.id);
      if (val == nullptr) {
        continue;
      }
      if (val->is_string()) {
        const auto s = val->get<std::string>();
        if (!field.desktop.tokens.empty()) {
          if (const auto ui = fromWireToken(s, field.desktop)) {
            model.set(field, std::string(*ui));
          }
        } else {
          model.set(field, s);
        }
      } else if (val->is_boolean()) {
        model.set(field, val->get<bool>());
      } else if (field.desktop.percent && val->is_number()) {
        if (const auto rounded = boundedInt(val->get<double>() * 100.0, field)) {
          model.set(field, *rounded);
        }
      } else if (field.desktop.stringInt && val->is_number_integer()) {
        model.set(field, std::to_string(val->get<int>()));
      } else if (val->is_number()) {
        if (const auto rounded = boundedInt(val->get<double>(), field)) {
          model.set(field, *rounded);
        }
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
    const Setting& field = setting(key);
    if (!field.desktop.synced) {
      return {};
    }
    const auto encoded = valueToJson(model.get(field), field.desktop);
    if (encoded.is_null()) {
      return std::unexpected("unsupported setting value type for " + std::string(key));
    }
    const auto* baseVal = lookupPath(m_base, key);
    const bool matchesBase = baseVal != nullptr && matchesJson(*baseVal, encoded);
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
    for (const Setting& field : settings()) {
      if (field.page == pageId && field.desktop.synced) {
        unset.push_back(field.id);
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
