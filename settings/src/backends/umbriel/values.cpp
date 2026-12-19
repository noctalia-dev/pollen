#include "backends/umbriel/values.h"

#include "render/core/color.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <set>

namespace pollen::umbriel {
  namespace {
    std::string token(std::string_view label) {
      auto result = StringUtils::toLower(label);
      std::ranges::replace(result, ' ', '_');
      return result;
    }

    ConfigValue choice(const Setting& field, const std::string& label) {
      const auto& id = field.id;
      if (label == "Yes" || label == "No") {
        return label == "Yes";
      }
      if (id == "general.mod_key" || field.source == ChoiceSource::Outputs) {
        return label;
      }
      if (id.ends_with(".scroll_button")) {
        return "Mouse" + label;
      }
      if (id.starts_with("hot_corners.")) {
        if (label == "Workspace overview") {
          return "overview-open";
        }
        if (label == "Window overview") {
          return "overview-open spread";
        }
        return "spawn noctalia msg panel-toggle launcher";
      }
      if (id == "output.bit_depth") {
        return label == "10 bit" ? 10 : 8;
      }
      if (id == "output.scale") {
        return outputScale(label).value_or(1);
      }
      if (id == "output.vrr" && label == "Off") {
        return "disabled";
      }
      if (id.ends_with(".scroll_method") && label == "Off") {
        return "none";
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
      return it == names.end() ? token(label) : std::string(it->second);
    }

    bool validList(const Setting& field, const StringList& items) {
      std::set<std::string_view> seen;
      for (const auto& item : items) {
        if (item.empty()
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
      if (field.id == "layout.gap") {
        return n >= 0 && n <= 500;
      }
      if (field.id == "appearance.blur.radius") {
        return n >= 0 && n <= 100;
      }
      if (field.id == "input.keyboard.repeat_rate") {
        return n >= 0 && n <= 1000;
      }
      if (field.id == "input.keyboard.repeat_delay" || field.id == "input.focus.hover_raise_delay_ms") {
        return n >= 0 && n <= 10000;
      }
      return n >= field.minimum && n <= field.maximum;
    }
  } // namespace

  std::optional<double> outputScale(std::string_view label) {
    if (label.ends_with('%')) {
      if (auto percent = StringUtils::parseDotDecimal<double>(label.substr(0, label.size() - 1));
          percent && *percent >= 25 && *percent <= 400) {
        return *percent / 100;
      }
    }
    return std::nullopt;
  }

  bool inherits(const Setting& field, const Value& value) {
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
          || (field.id.starts_with("hot_corners.") && *label == "None");
    }
    return label->empty()
        && (field.control == Control::Color
            || field.id == "input.tablet.calibration_matrix"
            || field.storage == Storage::Entry);
  }

  int numberScale(const Setting& field) {
    if (field.id == "animation.windows_drag.settle_after_pause_s") {
      return 1000;
    }
    if (field.id == "input.drag_edge_scroll.max_speed"
        || field.id == "input.focus.follows_mouse_max_scroll"
        || field.id == "output.sdr_white") {
      return 1;
    }
    if (field.unit == "%"
        || field.unit.starts_with(" × 0.01")
        || field.id.ends_with("_fraction")
        || field.id == "input.device[].sensitivity"
        || field.id == "output.scale") {
      return 100;
    }
    return 0;
  }

  std::optional<ConfigValue> configValue(const Setting& field, const Value& value) {
    if (value.index() != field.initial.index() && !(field.rulePattern() && std::holds_alternative<StringList>(value))) {
      return {};
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
      return *flag;
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
      if (field.control == Control::Choice) {
        if (field.source != ChoiceSource::Outputs && !std::ranges::contains(field.choices, *text)) {
          if (field.source == ChoiceSource::AnimationCurves && !text->empty()) {
            return *text;
          }
          return {};
        }
        return choice(field, *text);
      }
      if (field.id == "input.tablet.calibration_matrix") {
        NumberList numbers;
        for (auto part : StringUtils::splitWhitespace(StringUtils::replaceAll(*text, ",", " "))) {
          auto n = StringUtils::parseDotDecimal<double>(part);
          if (!n || !std::isfinite(*n)) {
            return {};
          }
          numbers.push_back(*n);
        }
        if (numbers.size() != 6) {
          return {};
        }
        return numbers;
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
      if (field.id.ends_with("layout.extent_presets")) {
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
        std::ranges::transform(result, result.begin(), token);
      }
      return result;
    }
    const auto n = field.control == Control::OptionalStepper ? std::get<std::optional<int>>(value)
                                                             : std::optional(std::get<int>(value));
    if (!n || *n < field.minimum || *n > field.maximum) {
      return {};
    }
    if (int scale = numberScale(field)) {
      return static_cast<double>(*n) / scale;
    }
    return *n;
  }

  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value) {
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
      if (const auto* text = std::get_if<std::string>(&value); text
          && !text->empty()
          && (field.source == ChoiceSource::AnimationCurves
              || field.id == "input.keyboard.layout"
              || field.id.starts_with("hot_corners."))) {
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
      if (field.id.ends_with("layout.extent_presets") && configValue(field, parts)) {
        return parts;
      }
      if (field.id == "input.tablet.calibration_matrix" && parts.size() == 6) {
        return StringUtils::join(parts, " ");
      }
      return {};
    }
    if (field.rulePattern() && std::holds_alternative<StringList>(value)) {
      return std::get<StringList>(value);
    }
    if (field.id == "window_rule[].match.layout" && std::holds_alternative<std::string>(value)) {
      return displayValue(field, StringList{std::get<std::string>(value)});
    }
    if (field.control == Control::Text || field.control == Control::Scratchpad || field.control == Control::Color) {
      const auto* text = std::get_if<std::string>(&value);
      if (text && field.id != "input.tablet.calibration_matrix" && validText(field, *text)) {
        return *text;
      }
      return {};
    }
    if (field.control == Control::MultiSelect
        || field.control == Control::List
        || field.control == Control::ChordList) {
      const auto* items = std::get_if<StringList>(&value);
      if (!items) {
        return {};
      }
      StringList result = *items;
      if (!field.choices.empty()) {
        for (auto& item : result) {
          auto it = std::ranges::find(field.choices, item, token);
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
    if (int scale = numberScale(field)) {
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
} // namespace pollen::umbriel
