#include "backends/umbriel/schema.h"

#include "backends/umbriel/document.h"
#include "catalog/value_codec.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace pollen::umbriel {
  namespace {
    using Rows = std::map<std::string_view, const Json*>;

    bool loaded = false;

    const Json* findRow(const Rows& rows, const Setting& field) {
      auto path = field.umbriel.describedBy.empty() ? field.id : field.umbriel.describedBy;
      if (field.storage == Storage::Output) {
        path.replace(0, std::string_view("output").size(), "output.<name>");
      }
      const auto row = rows.find(path);
      return row == rows.end() ? nullptr : row->second;
    }

    void applyLimits(Setting& field, const Json& row) {
      const auto scale = std::max(field.umbriel.scale, 1);
      if (const auto& min = lookup(row, "min"); min.is_number()) {
        field.minimum = static_cast<int>(std::lround(min.get<double>() * scale));
      }
      if (const auto& max = lookup(row, "max"); max.is_number()) {
        field.maximum = static_cast<int>(std::lround(max.get<double>() * scale));
      }
    }

    // Every choice is offered and every offer accepted. Labels stay here, so a new value has to be given one.
    bool sameChoices(const Setting& field, const Json& row) {
      if (field.choices.empty() || field.source == ChoiceSource::Outputs) {
        return true;
      }
      auto offered = Json::array();
      for (const auto& label : field.choices) {
        const bool many = std::holds_alternative<StringList>(field.initial);
        if (inherits(field, label)) {
          continue;
        }
        const auto value = configValue(field, many ? Value(StringList{label}) : Value(label));
        if (!value) {
          return false;
        }
        const auto wire = encode(*value);
        offered.push_back(many ? wire.front() : wire);
      }
      const auto& accepted = lookup(row, "values");
      if (accepted.is_null()) {
        return std::ranges::all_of(offered, [&](const Json& value) {
          return !value.is_number() || (value >= lookup(row, "min") && value <= lookup(row, "max"));
        });
      }
      const auto within = [](const Json& values, const Json& all) {
        return std::ranges::all_of(values, [&](const Json& value) { return std::ranges::contains(all, value); });
      };
      // A choice can also stand for a number or a list, which `values` does not name.
      const bool otherForms = row.at("type").get_ref<const std::string&>().starts_with("int_or_");
      return within(accepted, offered) && (otherForms || within(offered, accepted));
    }

    // Whether the control can show that Umbriel has no value.
    bool showsUnset(const Setting& field) {
      switch (field.control) {
      case Control::Toggle:
      case Control::Range:
      case Control::Stepper:
        return false;
      case Control::Choice:
      case Control::Segmented:
        return inherits(field, field.choices.front());
      default:
        return true;
      }
    }

    bool applyDefault(Setting& field, const Json& row) {
      const auto& value = lookup(row, "default");
      if (value.is_null() || !field.umbriel.describedBy.empty()) {
        return field.initialWhenUnset || showsUnset(field);
      }
      const auto read = readValue(Json{{"value", value}}, "value", field);
      if (!read || field.initialWhenUnset) {
        return false;
      }
      if (!*read) {
        return true; // Empty text that means unset.
      }
      auto initial = displayValue(field, **read);
      if (!initial) {
        return false;
      }
      field.initial = std::move(*initial);
      return true;
    }
  } // namespace

  StringList applySchema(const Json& options) {
    Rows rows;
    for (const auto& option : options) {
      rows.emplace(option.at("path").get_ref<const std::string&>(), &option);
    }
    StringList unknown;
    defineSettings([&](Setting& field) {
      if (!field.usesUmbriel() || field.storage == Storage::Motion || field.inGuiOnly) {
        return;
      }
      const auto* row = findRow(rows, field);
      if (row) {
        applyLimits(field, *row);
      }
      if (!row || !sameChoices(field, *row) || !applyDefault(field, *row)) {
        unknown.push_back(field.id);
      }
    });
    loaded = true;
    return unknown;
  }

  bool schemaLoaded() { return loaded; }
} // namespace pollen::umbriel
