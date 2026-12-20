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

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  ipc::Deadline Store::deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

  bool Store::hasSyncedKeysForPage(std::string_view pageId) {
    return std::ranges::any_of(settings(), [pageId](const Setting& field) {
      return field.page == pageId && field.usesDesktop();
    });
  }

  std::expected<nlohmann::json, std::string> Store::dump() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configDump(m_socket, deadline());
  }

  std::expected<void, std::string>
  Store::applyOverrides(Model& model, const nlohmann::json& set, const nlohmann::json& unset) {
    auto current = dump();
    if (!current) {
      return std::unexpected(current.error());
    }
    const auto changed = [&](const std::string& key) {
      const auto differs = [&](const auto& previous, const auto& next) {
        const auto* a = lookupPath(previous, key);
        const auto* b = lookupPath(next, key);
        return a && b ? *a != *b : a != b;
      };
      return differs(m_base, current->at("base")) || differs(m_overrides, current->at("overrides"));
    };
    for (const auto& [key, value] : set.items()) {
      if (changed(key)) {
        return std::unexpected("Desktop setting changed: " + key);
      }
    }
    for (const auto& key : unset) {
      if (changed(key.get_ref<const std::string&>())) {
        return std::unexpected("Desktop setting changed: " + key.get<std::string>());
      }
    }
    auto result = ipc::configOverrides(m_socket, set, unset, false, deadline());
    if (!result) {
      return std::unexpected(result.error());
    }
    m_base = std::move(current->at("base"));
    hydrate(model, std::move(*result));
    return {};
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

  void Store::hydrate(Model& model, nlohmann::json reply) {
    m_effective = std::move(reply.at("effective"));
    m_overrides = std::move(reply.at("overrides"));
    for (const Setting& field : settings()) {
      if (!field.usesDesktop()) {
        continue;
      }
      const auto* val = lookupPath(m_effective, field.id);
      if (!val) {
        model.set(field, field.initial);
      } else if (val->is_string()) {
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
      model.desktopState.insert_or_assign(
          field.id, Model::DesktopState{model.get(field), lookupPath(m_overrides, field.id) != nullptr}
      );
    }
  }

  std::expected<void, std::string> Store::load(Model& model) {
    auto dumped = dump();
    if (!dumped) {
      return std::unexpected(dumped.error());
    }
    m_base = std::move(dumped->at("base"));
    hydrate(model, std::move(*dumped));
    return {};
  }

  bool Store::refresh(Model& model, nlohmann::json snapshot) {
    if (snapshot.at("base") == m_base
        && snapshot.at("overrides") == m_overrides
        && snapshot.at("effective") == m_effective) {
      return false;
    }
    for (const auto& [id, state] : model.desktopState) {
      if (model.get(id) != state.saved) {
        return false;
      }
    }
    m_base = std::move(snapshot.at("base"));
    hydrate(model, std::move(snapshot));
    return true;
  }

  std::expected<void, std::string> Store::save(Model& model) {
    nlohmann::json set, unset;
    for (const auto& field : settings()) {
      if (!field.usesDesktop()) {
        continue;
      }
      const auto& state = model.desktopState.at(field.id);
      const auto& value = model.get(field);
      if (value == state.saved) {
        continue;
      }
      auto encoded = valueToJson(value, field.desktop);
      if (encoded.is_null()) {
        return std::unexpected("unsupported setting value type for " + field.id);
      }
      const auto* base = lookupPath(m_base, field.id);
      if (base && matchesJson(*base, encoded)) {
        unset.push_back(field.id);
      } else {
        set[field.id] = std::move(encoded);
      }
    }
    if (set.empty() && unset.empty()) {
      return {};
    }
    return applyOverrides(model, set, unset);
  }

  std::expected<void, std::string> Store::resetPage(Model& model, std::string_view pageId) {
    nlohmann::json unset = nlohmann::json::array();
    for (const Setting& field : settings()) {
      if (field.page == pageId && field.usesDesktop() && model.desktopState.at(field.id).overridden) {
        unset.push_back(field.id);
      }
    }
    if (unset.empty()) {
      return {};
    }
    return applyOverrides(model, nullptr, unset);
  }

} // namespace pollen::desktop
