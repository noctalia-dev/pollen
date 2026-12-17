#include "umbriel/document.h"

#include "umbriel/values.h"
#include "util/string_utils.h"

#include <utility>

namespace pollen::umbriel {
  ReadValue readValue(const toml::table& document, std::string_view path, const Setting& field) {
    const toml::node* node = &document;
    for (auto part : StringUtils::split(path, '.')) {
      if (!node->is_table()) {
        return std::unexpected("Expected a table above " + field.id);
      }
      node = node->as_table()->get(part);
      if (!node) {
        return std::nullopt;
      }
    }
    const auto invalid = std::unexpected("Invalid value for " + field.id);
    if (const auto* flag = node->as_boolean()) {
      return flag->get();
    }
    if (const auto* text = node->as_string()) {
      if (field.id == "layout.new_exits_fullscreen") {
        if (text->get() == "all") {
          return StringList{"tiled", "floating", "pinned"};
        }
        return StringList{text->get()};
      }
      return text->get();
    }
    if (const auto* list = node->as_array()) {
      if (field.id == "layout.extent_presets" || field.id == "input.tablet.calibration_matrix") {
        NumberList numbers;
        for (const auto& item : *list) {
          auto n = item.value<double>();
          if (!n) {
            return invalid;
          }
          numbers.push_back(*n);
        }
        return numbers;
      }
      StringList items;
      for (const auto& item : *list) {
        if (!item.is_string()) {
          return invalid;
        }
        items.push_back(item.as_string()->get());
      }
      return items;
    }
    if (numberScale(field)) {
      if (auto n = node->value<double>()) {
        return *n;
      }
    } else if (const auto* n = node->as_integer(); n && std::in_range<int>(n->get())) {
      if (field.id == "window_rule[].default_workspace") {
        return std::to_string(n->get());
      }
      return static_cast<int>(n->get());
    }
    return invalid;
  }

  void patch(toml::table& table, std::string_view path, const std::optional<ConfigValue>& value) {
    const auto dot = path.find('.');
    if (dot == std::string_view::npos) {
      if (!value) {
        table.erase(path);
        return;
      }
      std::visit(
          [&](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, NumberList> || std::is_same_v<T, StringList>) {
              toml::array array;
              for (const auto& item : v) {
                array.push_back(item);
              }
              table.insert_or_assign(path, std::move(array));
            } else {
              table.insert_or_assign(path, v);
            }
          },
          *value
      );
      return;
    }
    const auto key = path.substr(0, dot);
    const auto it = table.insert(key, toml::table{}).first;
    auto& child = *it->second.as_table();
    patch(child, path.substr(dot + 1), value);
    if (child.empty()) {
      table.erase(it);
    }
  }

  Result readField(const toml::table& row, std::string_view key, const Setting& field, Values& fields) {
    auto raw = readValue(row, key, field);
    if (!raw) {
      return std::unexpected(raw.error());
    }
    if (!*raw) {
      return {};
    }
    auto value = displayValue(field, **raw);
    if (!value) {
      return std::unexpected("Invalid value for " + field.id);
    }
    fields.emplace(field.id, std::move(*value));
    return {};
  }

  Result writeField(toml::table& row, std::string_view key, const Setting& field, const Values& fields) {
    const auto it = fields.find(field.id);
    if (it == fields.end()) {
      if (row.at_path(key)) {
        patch(row, key, {});
      }
      return {};
    }
    // Keep an untouched value at its original precision even when the control rounds it.
    auto saved = readValue(row, key, field);
    if (saved && *saved && displayValue(field, **saved) == it->second) {
      return {};
    }
    auto value = configValue(field, it->second);
    if (!value) {
      return std::unexpected("Invalid value for " + field.id);
    }
    patch(row, key, value);
    return {};
  }
} // namespace pollen::umbriel
