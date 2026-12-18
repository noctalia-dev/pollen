#include "backends/umbriel/document.h"

#include "backends/umbriel/values.h"
#include "util/string_utils.h"

#include <algorithm>
#include <limits>

namespace pollen::umbriel {
  const Json& lookup(const Json& document, std::string_view key) {
    static const Json missing;
    const auto it = document.find(key);
    return it == document.end() ? missing : *it;
  }

  const Json& atPath(const Json& document, std::string_view path) {
    const auto* node = &document;
    for (const auto& part : StringUtils::split(path, '.')) {
      node = &lookup(*node, part);
    }
    return *node;
  }

  ReadValue readValue(const Json& document, std::string_view path, const Setting& field) {
    if (path.ends_with(".scroll_factor.horizontal") || path.ends_with(".scroll_factor.vertical")) {
      const auto& factor = atPath(document, path.substr(0, path.rfind('.')));
      if (factor.is_number()) {
        return factor.get<double>();
      }
    }
    const auto& node = atPath(document, path);
    // Umbriel reports unset decoration sizes as -1 and an unspecified XKB layout as an empty string.
    if (node.is_null()
        || (field.globalOverride() && field.control == Control::OptionalStepper && node == -1)
        || (field.id == "input.keyboard.layout" && node.is_string() && node.get_ref<const std::string&>().empty())) {
      return std::nullopt;
    }
    if (node.is_boolean()) {
      return node.get<bool>();
    }
    if (node.is_string()) {
      auto text = node.get<std::string>();
      if (field.id.ends_with("layout.new_exits_fullscreen")) {
        return text == "all" ? StringList{"tiled", "floating", "pinned"} : StringList{text};
      }
      return text;
    }
    if (node.is_array()) {
      if (field.id.ends_with("layout.extent_presets") || field.id == "input.tablet.calibration_matrix") {
        if (std::ranges::all_of(node, &Json::is_number)) {
          return node.get<NumberList>();
        }
      } else if (std::ranges::all_of(node, &Json::is_string)) {
        return node.get<StringList>();
      }
    }
    if (numberScale(field) && node.is_number()) {
      return node.get<double>();
    }
    if (node.is_number_integer()
        && node >= std::numeric_limits<int>::min()
        && node <= std::numeric_limits<int>::max()) {
      if (field.workspaceReference()) {
        return std::to_string(node.get<int>());
      }
      return node.get<int>();
    }
    return std::unexpected("Invalid value for " + field.id);
  }

  Json encode(const ConfigValue& value) {
    return std::visit([](const auto& item) -> Json { return item; }, value);
  }

  void patch(Json& table, std::string_view path, const Json& value) {
    const auto dot = path.find('.');
    const auto key = std::string(path.substr(0, dot));
    if (dot == path.npos) {
      if (value.is_null()) {
        table.erase(key);
      } else {
        table[key] = value;
      }
      return;
    }
    if (value.is_null() && !table.contains(key)) {
      return;
    }
    auto& child = table[key];
    if (!child.is_object()) {
      if (value.is_null()) {
        return;
      }
      child = Json::object();
    }
    patch(child, path.substr(dot + 1), value);
    if (child.empty()) {
      table.erase(key);
    }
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
