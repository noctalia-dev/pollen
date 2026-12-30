#include "backends/config_document.h"

#include "backends/desktop/notification_filters.h"

namespace pollen {
  using nlohmann::json;

  const json& lookup(const json& document, std::string_view key) {
    static const json missing;
    const auto it = document.find(key);
    return it == document.end() ? missing : *it;
  }

  const json& atPath(const json& document, std::string_view path) {
    const auto* node = &document;
    while (true) {
      const auto dot = path.find('.');
      node = &lookup(*node, path.substr(0, dot));
      if (dot == path.npos || node->is_null()) {
        return *node;
      }
      path.remove_prefix(dot + 1);
    }
  }

  json encode(const ConfigValue& value) {
    return std::visit(
        [](const auto& item) -> json {
          if constexpr (std::is_same_v<std::decay_t<decltype(item)>, NotificationFilters>) {
            return desktop::filterTable(item);
          } else {
            return item;
          }
        },
        value
    );
  }

  void patch(json& table, std::string_view path, const json& value) {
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
      child = json::object();
    }
    patch(child, path.substr(dot + 1), value);
    if (child.empty()) {
      table.erase(key);
    }
  }
} // namespace pollen
