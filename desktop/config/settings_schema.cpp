#include "config/settings_schema.h"

#include "config/config_parse.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_sections.h"
#include "config/schema/engine.h"
#include "config/toml_json.h"
#include "pollen-desktop-ipc/settings_schema.h"

#include <ranges>
#include <string_view>
#include <vector>

namespace pollen::desktop::config {
  namespace {
    namespace wire = ipc::settings_schema;

    void
    add(nlohmann::json& out, std::string_view section, const toml::table& defaults,
        const std::vector<schema::DescribedKey>& keys) {
      const auto values = tomlTableToJson(defaults);
      for (const auto& [path, constraint] : keys) {
        auto row = nlohmann::json::object();
        const auto* node = &values;
        for (const auto part : std::views::split(std::string_view(path).substr(section.size() + 1), '.')) {
          const auto it = node->find(std::string_view(part));
          if (it == node->end()) {
            node = nullptr;
            break;
          }
          node = &*it;
        }
        if (node != nullptr) {
          row[wire::defaultValue] = *node;
        }
        if (constraint.min) {
          row[wire::min] = *constraint.min;
        }
        if (constraint.max) {
          row[wire::max] = *constraint.max;
        }
        if (constraint.percentMax) {
          row[wire::percentMax] = *constraint.percentMax;
        }
        if (!constraint.values.empty()) {
          row[wire::values] = constraint.values;
        }
        out[path] = std::move(row);
      }
    }
  } // namespace

  nlohmann::json settingsSchemaJson() {
    auto out = nlohmann::json::object();
    // Parsing an empty config also seeds the defaults no struct holds, such as the idle behaviors.
    Config defaults;
    parseConfigTable({}, defaults, false, false);
    for (const auto& section : schema::sections()) {
      const auto table = section.write(defaults);
      std::vector<schema::DescribedKey> keys;
      section.describe(table, keys);
      add(out, section.name, table, keys);
    }
    const BarConfig bar;
    const auto table = schema::writeTable(bar, schema::barFieldsSchema());
    std::vector<schema::DescribedKey> keys;
    schema::describeKeys(table, schema::barFieldsSchema(), "bar", keys);
    add(out, "bar", table, keys);
    // The position is parsed outside the field schema.
    out["bar.position"] = {{wire::defaultValue, bar.position}, {wire::values, {"top", "bottom", "left", "right"}}};
    return out;
  }
} // namespace pollen::desktop::config
