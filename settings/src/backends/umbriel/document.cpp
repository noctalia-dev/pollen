#include "backends/umbriel/document.h"

#include "catalog/value_codec.h"

#include <algorithm>
#include <limits>
#include <set>

namespace pollen::umbriel {
  ReadValue readValue(const Json& document, std::string_view path, const Setting& field) {
    if (field.umbriel.scalarParent) {
      const auto& factor = atPath(document, path.substr(0, path.rfind('.')));
      if (factor.is_number()) {
        return factor.get<double>();
      }
    }
    const auto& node = atPath(document, path);
    // Umbriel reports unset decoration sizes as -1 and an unspecified XKB layout as an empty string.
    if (node.is_null()
        || (field.storage == Storage::Compositor && field.control == Control::OptionalStepper && node == -1)
        || (field.umbriel.emptyAbsent && node.is_string() && node.get_ref<const std::string&>().empty())) {
      return std::nullopt;
    }
    if (node.is_boolean()) {
      return node.get<bool>();
    }
    if (node.is_string()) {
      auto text = node.get<std::string>();
      if (field.umbriel.shape == WireShape::AllOrList) {
        return text == "all" ? StringList{"tiled", "floating", "pinned"} : StringList{text};
      }
      return text;
    }
    if (node.is_array()) {
      if (field.umbriel.shape == WireShape::ExtentPresets || field.umbriel.shape == WireShape::Numbers6) {
        if (std::ranges::all_of(node, &Json::is_number)) {
          return node.get<NumberList>();
        }
      } else if (std::ranges::all_of(node, &Json::is_string)) {
        return node.get<StringList>();
      }
    }
    if (field.umbriel.scale && node.is_number()) {
      return node.get<double>();
    }
    if (node.is_number_integer()
        && node >= std::numeric_limits<int>::min()
        && node <= std::numeric_limits<int>::max()) {
      if (field.workspaceTarget) {
        return std::to_string(node.get<int>());
      }
      return node.get<int>();
    }
    return std::unexpected("Invalid value for " + field.id);
  }

  namespace {
    std::string segment(const std::string& key) {
      return key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == key.npos
          ? key
          : Json(key).dump();
    }
  } // namespace

  // Only touch edited paths. Keybinds and ordered lists are indivisible (keybindsAndRules).
  Result
  changes(const Json& before, const Json& after, const Json& current, Json& set, Json& unset, const std::string& path) {
    std::set<std::string> keys;
    for (const auto* layer : {&before, &after}) {
      for (const auto& [key, value] : layer->items()) {
        keys.insert(key);
      }
    }
    for (const auto& key : keys) {
      const auto& from = lookup(before, key);
      const auto& to = lookup(after, key);
      const auto& live = lookup(current, key);
      if (from == to || live == to) {
        continue;
      }
      const auto id = path.empty() ? segment(key) : path + "." + segment(key);
      if (path != "keybinds"
          && (from.is_object() || from.is_null())
          && (to.is_object() || to.is_null())
          && (live.is_object() || live.is_null())) {
        if (auto result = changes(from, to, live, set, unset, id); !result) {
          return result;
        }
        continue;
      }
      if (live != from) {
        return std::unexpected("Another change was saved for " + id);
      }
      // Umbriel merges tables recursively. Clear stale options before replacing a keybind table.
      if (to.is_null() || (from.is_object() && to.is_object())) {
        unset.push_back(id);
      }
      if (!to.is_null()) {
        set[id] = to;
      }
    }
    return {};
  }

  Result readField(const Json& row, std::string_view key, const Setting& field, Values& fields) {
    auto raw = readValue(row, key, field);
    if (!raw) {
      return std::unexpected(raw.error());
    }
    if (*raw) {
      auto value = displayValue(field, **raw);
      if (!value) {
        return std::unexpected("Invalid value for " + field.id);
      }
      fields.emplace(field.id, std::move(*value));
    }
    return {};
  }

  Result writeField(Json& row, std::string_view key, const Setting& field, const Values& fields) {
    const auto it = fields.find(field.id);
    if (it == fields.end()) {
      patch(row, key, nullptr);
      return {};
    }
    // Preserve the compositor's original precision for unchanged rounded controls.
    auto saved = readValue(row, key, field);
    if (saved && *saved && displayValue(field, **saved) == it->second) {
      return {};
    }
    auto value = configValue(field, it->second);
    if (!value) {
      return std::unexpected("Invalid value for " + field.id);
    }
    patch(row, key, encode(*value));
    return {};
  }
} // namespace pollen::umbriel
