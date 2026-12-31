#include "catalog/value_codec.h"

#include "features/environment/variables.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/plugin_id.h"
#include "render/core/color.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <set>

namespace pollen {
  std::string choiceToken(std::string_view label) {
    auto result = StringUtils::toLower(label);
    std::ranges::replace(result, ' ', '_');
    return result;
  }

  namespace {
    ConfigValue choice(const Setting& field, const std::string& label) {
      if (label == "Yes" || label == "No") {
        return label == "Yes";
      }
      for (const auto& [name, value] : field.umbriel.tokens) {
        if (name == label) {
          return value;
        }
      }
      if (field.umbriel.raw || field.source == ChoiceSource::Outputs) {
        return label;
      }
      static const std::map<std::string_view, std::string_view> names{
          {"English (US)", "us"},
          {"English (UK)", "gb"},
          {"German", "de"},
          {"French", "fr"},
          {"Workspace overview", "overview"},
          {"Window overview", "overview_spread"},
          {"Snap to half", "region"},
          {"Snap to quarter", "region"},
          {"Do nothing", "none"},
          {"Finger count", "clickfinger"},
          {"Right button", "left_right_middle"},
          {"Middle button", "left_middle_right"},
          {"Briefly", "timeout"},
          {"Until the next tap", "sticky"},
          {"Two fingers", "two_finger"},
          {"Ease out", "easeout"},
          {"Landscape", "normal"},
          {"Rotate 90°", "90"},
          {"Rotate 180°", "180"},
          {"Rotate 270°", "270"},
          {"Mirrored", "flipped"},
          {"Mirror and rotate 90°", "flipped-90"},
          {"Mirror and rotate 180°", "flipped-180"},
          {"Mirror and rotate 270°", "flipped-270"},
          {"Any fullscreen", "fullscreen_any"},
          {"From display (EDID)", "edid"},
          {"Gamma 2.2", "gamma22"},
      };
      auto it = names.find(label);
      return it == names.end() ? choiceToken(label) : std::string(it->second);
    }

    bool hasFixedDesktopChoices(const Setting& field) {
      return !field.choices.empty()
          && field.source != ChoiceSource::Outputs
          && field.source != ChoiceSource::GtkThemes
          && field.source != ChoiceSource::QtWidgetStyles
          && field.source != ChoiceSource::QtColorSchemes
          && field.source != ChoiceSource::IconThemes
          && field.source != ChoiceSource::Palettes
          && field.source != ChoiceSource::RecordingInputs;
    }

    bool validList(const Setting& field, const StringList& items) {
      std::set<std::string_view> seen;
      for (const auto& item : items) {
        if (item.empty()
            || (field.id == "plugins.enabled" && (!desktop::ipc::isValidPluginId(item) || !seen.insert(item).second))
            || ((field.id == "control_center.home_left" || field.id == "control_center.home_right")
                && item != desktop::ipc::control_center::kSpacer
                && !seen.insert(item).second)
            || (!field.choices.empty() && (!std::ranges::contains(field.choices, item) || !seen.insert(item).second))) {
          return false;
        }
      }
      return true;
    }

    bool validText(const Setting& field, const std::string& text) {
      if (field.control != Control::Color) {
        return true;
      }
      Color parsed;
      return (text.size() == 7 || text.size() == 9) && text.starts_with('#') && tryParseHexColor(text, parsed);
    }

    bool validInteger(const Setting& field, int n) {
      return n >= field.umbriel.readMin.value_or(field.minimum) && n <= field.umbriel.readMax.value_or(field.maximum);
    }
  } // namespace

  std::string desktopToken(const Setting& field, const std::string& value) {
    for (const auto& [label, wire] : field.desktop.tokens) {
      if (label == value) {
        return wire;
      }
    }
    return field.desktop.normalizedChoices || std::holds_alternative<StringList>(field.initial) ? choiceToken(value)
                                                                                                : value;
  }

  std::optional<int> parseLengthValue(std::string_view spec) {
    const bool percent = spec.ends_with('%');
    if (!percent && !spec.ends_with("px")) {
      return {};
    }
    spec.remove_suffix(percent ? 1 : 2);
    int n;
    const auto [end, error] = std::from_chars(spec.data(), spec.data() + spec.size(), n);
    if (error != std::errc{} || end != spec.data() + spec.size() || n < 0) {
      return {};
    }
    return n;
  }

  bool validLength(const Setting& field, std::string_view spec) {
    const auto n = parseLengthValue(spec);
    return n && *n >= field.minimum && *n <= (spec.ends_with('%') ? field.percentMaximum : field.maximum);
  }

  bool inherits(const Setting& field, const Value& value) {
    if (const auto* variables = std::get_if<VariableMap>(&value)) {
      return field.id == kEnvironment && variables->empty();
    }
    if (field.storage == Storage::Desktop) {
      return value == Value{""}
      && (field.control == Control::FontFamily
          || (field.control == Control::Color && field.id != "wallpaper.fill_color"));
    }
    if (const auto* n = std::get_if<std::optional<int>>(&value)) {
      return field.control == Control::OptionalStepper && !*n;
    }
    const auto* label = std::get_if<std::string>(&value);
    if (!label) {
      return false;
    }
    if (field.control == Control::Choice && std::ranges::contains(field.choices, *label)) {
      return *label == "Inherit"
          || *label == "Inherit default"
          || *label == "Automatic"
          || *label == "Device default"
          || *label == "Default"
          || *label == "Any"
          || std::ranges::contains(field.umbriel.inheritLabels, *label);
    }
    return label->empty() && (field.control == Control::Color || field.storage == Storage::Entry);
  }

  std::optional<ConfigValue> configValue(const Setting& field, const Value& value) {
    if (value.index() != field.initial.index() && !(field.rulePattern() && std::holds_alternative<StringList>(value))) {
      return {};
    }
    if (const auto* filters = std::get_if<NotificationFilters>(&value)) {
      return *filters;
    }
    if (const auto* variables = std::get_if<VariableMap>(&value)) {
      if (environment::valid(*variables)) {
        return *variables;
      }
      return {};
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
      return *flag;
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
      if (field.storage == Storage::Desktop) {
        if (hasFixedDesktopChoices(field) && !std::ranges::contains(field.choices, *text)) {
          return {};
        }
        return desktopToken(field, *text);
      }
      if (field.control == Control::Choice) {
        if (field.source != ChoiceSource::Outputs && !std::ranges::contains(field.choices, *text)) {
          if (field.acceptsCustom && !text->empty()) {
            return *text;
          }
          return {};
        }
        return choice(field, *text);
      }
      // Umbriel treats a quoted number as a workspace name. See checkRuleDrafts.
      if (field.workspaceTarget) {
        int index = 0;
        const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), index);
        if (error == std::errc{} && end == text->data() + text->size() && index >= 1 && index <= 64) {
          return index;
        }
      }
      if (validText(field, *text)) {
        return *text;
      }
      return {};
    }
    if (const auto* items = std::get_if<StringList>(&value)) {
      if (!validList(field, *items)) {
        return {};
      }
      if (field.umbriel.shape == WireShape::ExtentPresets) {
        NumberList numbers;
        for (const auto& item : *items) {
          const auto n = StringUtils::parseDotDecimal<double>(item);
          if (!n || !std::isfinite(*n) || *n < 0.1 || *n > 4.0) {
            return {};
          }
          numbers.push_back(*n);
        }
        return numbers;
      }
      StringList result = *items;
      if (!field.choices.empty()) {
        std::ranges::transform(result, result.begin(), [&](const std::string& item) {
          return field.storage == Storage::Desktop ? desktopToken(field, item) : choiceToken(item);
        });
      }
      return result;
    }
    const auto n = field.control == Control::OptionalStepper ? std::get<std::optional<int>>(value)
                                                             : std::optional(std::get<int>(value));
    if (!n || *n < field.minimum || *n > field.maximum) {
      return {};
    }
    if (field.storage == Storage::Desktop) {
      switch (field.desktop.unit) {
      case DesktopCodec::Unit::Percent:
        return *n / 100.0;
      case DesktopCodec::Unit::Tenths:
        return *n / 10.0;
      case DesktopCodec::Unit::Minutes:
        return *n * 60;
      case DesktopCodec::Unit::Native:
        return *n;
      }
    }
    if (int scale = field.umbriel.scale) {
      return static_cast<double>(*n) / scale;
    }
    return *n;
  }

  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value) {
    if (field.id == kNotificationFilters) {
      if (const auto* filters = std::get_if<NotificationFilters>(&value)) {
        return *filters;
      }
      return {};
    }
    if (field.id == kEnvironment) {
      if (const auto* variables = std::get_if<VariableMap>(&value); variables && environment::valid(*variables)) {
        return *variables;
      }
      return {};
    }
    if (field.storage == Storage::Desktop && std::holds_alternative<std::string>(field.initial)) {
      const auto* text = std::get_if<std::string>(&value);
      if (!text) {
        return {};
      }
      if (hasFixedDesktopChoices(field)) {
        for (const auto& label : field.choices) {
          if (desktopToken(field, label) == *text) {
            return label;
          }
        }
        return {};
      }
      return *text;
    }
    if (field.control == Control::Choice) {
      if (field.source == ChoiceSource::Outputs && std::holds_alternative<std::string>(value)) {
        return std::get<std::string>(value);
      }
      for (const auto& label : field.choices) {
        if (!inherits(field, label) && choice(field, label) == value) {
          return label;
        }
      }
      // Umbriel also accepts named Beziers, springs and easings beyond the picker presets.
      if (const auto* text = std::get_if<std::string>(&value); text && !text->empty() && field.acceptsCustom) {
        return *text;
      }
      return {};
    }
    if (field.control == Control::Toggle) {
      if (const auto* flag = std::get_if<bool>(&value)) {
        return *flag;
      }
      return {};
    }
    if (const auto* numbers = std::get_if<NumberList>(&value)) {
      StringList parts;
      for (auto n : *numbers) {
        if (!std::isfinite(n)) {
          return {};
        }
        parts.push_back(std::format("{}", n));
      }
      if (field.umbriel.shape == WireShape::ExtentPresets && configValue(field, parts)) {
        return parts;
      }
      return {};
    }
    if (field.rulePattern() && std::holds_alternative<StringList>(value)) {
      return std::get<StringList>(value);
    }
    if (field.umbriel.shape == WireShape::StringOrList && std::holds_alternative<std::string>(value)) {
      return displayValue(field, StringList{std::get<std::string>(value)});
    }
    if (field.control == Control::Text || field.control == Control::Scratchpad || field.control == Control::Color) {
      const auto* text = std::get_if<std::string>(&value);
      if (text && validText(field, *text)) {
        return *text;
      }
      return {};
    }
    if (field.control == Control::MultiSelect || field.control == Control::List) {
      const auto* items = std::get_if<StringList>(&value);
      if (!items) {
        return {};
      }
      StringList result = *items;
      if (!field.choices.empty()) {
        for (auto& item : result) {
          auto it = std::ranges::find(field.choices, item, [&](const std::string& label) {
            return field.storage == Storage::Desktop ? desktopToken(field, label) : choiceToken(label);
          });
          if (it == field.choices.end()) {
            return {};
          }
          item = *it;
        }
      }
      if (validList(field, result)) {
        return result;
      }
      return {};
    }
    int number;
    if (field.storage == Storage::Desktop) {
      const auto* integer = std::get_if<int>(&value);
      const auto* decimal = std::get_if<double>(&value);
      if (!integer && !decimal) {
        return {};
      }
      double n = integer ? *integer : *decimal;
      if (!std::isfinite(n)) {
        return {};
      }
      switch (field.desktop.unit) {
      case DesktopCodec::Unit::Percent:
        n *= 100;
        break;
      case DesktopCodec::Unit::Tenths:
        n *= 10;
        break;
      case DesktopCodec::Unit::Minutes:
        n /= 60;
        break;
      case DesktopCodec::Unit::Native:
        break;
      }
      return static_cast<int>(
          std::clamp(std::round(n), static_cast<double>(field.minimum), static_cast<double>(field.maximum))
      );
    }
    if (int scale = field.umbriel.scale) {
      const auto* n = std::get_if<double>(&value);
      if (!n
          || !std::isfinite(*n)
          || *n < field.minimum / static_cast<double>(scale)
          || *n > field.maximum / static_cast<double>(scale)) {
        return {};
      }
      number = static_cast<int>(std::lround(*n * scale));
    } else {
      const auto* n = std::get_if<int>(&value);
      if (!n || !validInteger(field, *n)) {
        return {};
      }
      number = *n;
    }
    if (field.control == Control::OptionalStepper) {
      return std::optional<int>{number};
    }
    return number;
  }
} // namespace pollen
