#include "backends/desktop/schema.h"

#include "backends/config_document.h"
#include "backends/desktop/bar_value.h"
#include "catalog/setting_fields.h"
#include "catalog/value_codec.h"
#include "pollen-desktop-ipc/settings_schema.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pollen::desktop {
  namespace {
    using Json = nlohmann::json;
    namespace wire = ipc::settings_schema;

    // Steps of the control per unit in the config.
    double controlScale(const Setting& field) {
      if (field.surface()) {
        return fields::percentUnit(field.unit) ? 100 : 1;
      }
      switch (field.desktop.unit) {
      case DesktopCodec::Unit::Percent:
        return 100;
      case DesktopCodec::Unit::Tenths:
        return 10;
      case DesktopCodec::Unit::Minutes:
        return 1.0 / 60;
      case DesktopCodec::Unit::Native:
        break;
      }
      return 1;
    }

    int bound(const Json& row, const char* key, double scale, int unlimited) {
      const auto& limit = lookup(row, key);
      return limit.is_number() ? static_cast<int>(std::lround(limit.get<double>() * scale)) : unlimited;
    }

    // Every choice is offered and every offer accepted. Labels stay here, so a new value has to be given one.
    bool sameChoices(const Setting& field, const Json& row) {
      if (field.choices.empty()
          || (field.source != ChoiceSource::Fixed && field.source != ChoiceSource::RecordingVideoCodecs)) {
        return true; // Free text, or found at run time.
      }
      const auto& values = lookup(row, wire::values);
      return values.size() == field.choices.size()
          && std::ranges::all_of(field.choices, [&](const std::string& choice) {
               return std::ranges::contains(values, Json(desktopToken(field, choice)));
             });
    }

    std::optional<Value> defaultValue(const Setting& field, const Json& node) {
      if (field.surface()) {
        return decodeBarValue(field, node);
      }
      const auto value = readValue(field.id, node);
      return value && *value ? displayValue(field, **value) : std::nullopt;
    }
  } // namespace

  std::expected<std::optional<ConfigValue>, std::string> readValue(const std::string& key, const Json& node) {
    if (node.is_null()) {
      return std::nullopt;
    }
    if (node.is_boolean()) {
      return node.get<bool>();
    }
    if (node.is_string()) {
      return node.get<std::string>();
    }
    if (node.is_number_float()) {
      return node.get<double>();
    }
    if (node.is_number_integer()
        && node >= std::numeric_limits<int>::min()
        && node <= std::numeric_limits<int>::max()) {
      return node.get<int>();
    }
    if (node.is_array()) {
      StringList values;
      for (const auto& item : node) {
        const auto& id = key == "shell.session.actions" ? lookup(item, "action")
            : key == "plugins.source"                   ? lookup(item, "name")
                                                        : item;
        if (!id.is_string()) {
          return std::unexpected("Expected a list of names");
        }
        if (key != "plugins.source" || lookup(item, "enabled") != false) {
          values.push_back(id.get<std::string>());
        }
      }
      return values;
    }
    return std::unexpected("Unsupported Desktop setting");
  }

  StringList applySchema(const Json& schema) {
    StringList unknown;
    defineSettings([&](Setting& field) {
      if ((field.storage != Storage::Desktop && !field.surface()) || field.inGuiOnly) {
        return;
      }
      const auto row = schema.find(field.id);
      if (row == schema.end()) {
        unknown.push_back(field.id);
        return;
      }
      if (field.control == Control::Range
          || field.control == Control::Stepper
          || field.control == Control::OptionalStepper
          || field.control == Control::FontWeight
          || field.control == Control::Length) {
        // Half the integer range leaves a stepper room to add without overflowing.
        constexpr int unlimited = std::numeric_limits<int>::max() / 2;
        const auto scale = controlScale(field);
        field.minimum = bound(*row, wire::min, scale, -unlimited);
        field.maximum = bound(*row, wire::max, scale, unlimited);
        field.percentMaximum = bound(*row, wire::percentMax, 1, field.percentMaximum);
      }
      if (!sameChoices(field, *row)) {
        unknown.push_back(field.id);
      }
      const auto initial = row->find(wire::defaultValue);
      if (initial == row->end()) {
        return; // Optional: unset is the default.
      }
      if (auto value = defaultValue(field, *initial)) {
        field.initial = std::move(*value);
      } else {
        unknown.push_back(field.id);
      }
    });
    return unknown;
  }
} // namespace pollen::desktop
