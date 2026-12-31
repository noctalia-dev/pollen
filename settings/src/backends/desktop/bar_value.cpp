#include "backends/desktop/bar_value.h"

#include "catalog/setting_fields.h"
#include "catalog/value_codec.h"
#include "ui/palette.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace pollen::desktop {
  namespace {
    using Json = nlohmann::json;

    int divisor(const Setting& field) {
      if (field.widget) {
        return field.widget->divisor;
      }
      if (fields::percentUnit(field.unit)) {
        return 100;
      }
      return field.id == "bar.widget_background.padding" || field.id == "bar.widget_background.radius" ? 1 : 0;
    }
  } // namespace

  std::optional<Value> decodeBarValue(const Setting& field, const Json& node) {
    switch (field.control) {
    case Control::Toggle:
      if (node.is_boolean()) {
        return node.get<bool>();
      }
      break;
    case Control::List:
      if (node.is_array() && std::ranges::all_of(node, &Json::is_string)) {
        return node.get<StringList>();
      }
      break;
    case Control::Length:
      if (node.is_number_integer() || node.is_string()) {
        auto spec = node.is_number_integer() ? node.dump() + "px" : node.get<std::string>();
        if (validLength(field, spec)) {
          return spec;
        }
      }
      break;
    case Control::FontWeight:
      if (node.is_number_integer() && node >= field.minimum && node <= field.maximum) {
        return node.get<int>();
      }
      break;
    case Control::OptionalStepper:
      if (node.is_null() || (field.widget && node == "auto")) {
        return Value(std::optional<int>{});
      }
      [[fallthrough]];
    case Control::Range:
    case Control::Stepper:
      if (node.is_number()) {
        const int scale = divisor(field);
        const double n = node.get<double>() * std::max(1, scale);
        // Desktop seeds some integer widget sizes as whole-valued floats.
        if (std::isfinite(n)
            && std::round(n) >= field.minimum
            && std::round(n) <= field.maximum
            && (scale || n == std::trunc(n))) {
          const int number = static_cast<int>(std::round(n));
          return field.control == Control::OptionalStepper ? Value(std::optional(number)) : Value(number);
        }
      }
      break;
    case Control::Choice:
    case Control::Segmented:
      if (field.widget && field.widget->integerChoice && node.is_number_integer()) {
        auto token = node.dump();
        if (std::ranges::contains(field.choices, token)) {
          return token;
        }
      }
      if (node.is_string()) {
        const auto& token = node.get_ref<const std::string&>();
        if (field.widget) {
          if (field.widget->dynamicChoices || std::ranges::contains(field.choices, token)) {
            return token;
          }
          return {};
        }
        const auto it =
            std::ranges::find(field.choices, token, [&](const auto& choice) { return desktopToken(field, choice); });
        if (it != field.choices.end()) {
          return *it;
        }
      }
      break;
    case Control::Color:
      if (node.is_string()) {
        const auto text = StringUtils::trimView(node.get_ref<const std::string&>());
        if (field.widget && text.empty()) {
          return std::string{};
        }
        if (text.empty() && field.id == "bar.widget_background.border_color") {
          return std::string{};
        }
        if (auto role = colorRoleFromToken(text)) {
          return std::string(colorRoleToken(*role));
        }
        Color color;
        if (tryParseHexColor(text, color)) {
          return text.starts_with('#') ? std::string(text) : "#" + std::string(text);
        }
      }
      break;
    case Control::FontFamily:
    case Control::Text:
      if (field.widget && field.widget->input != WidgetField::Input::Plain) {
        auto text = node.dump();
        if (field.widget->accepts(text)) {
          return text;
        }
        return {};
      }
      if (node.is_string()) {
        return node.get<std::string>();
      }
      break;
    default:
      break;
    }
    return std::nullopt;
  }

  Json encodeBarValue(const Setting& field, const Value& value) {
    if (const auto* flag = std::get_if<bool>(&value)) {
      return *flag;
    }
    if (const auto* list = std::get_if<StringList>(&value)) {
      return *list;
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
      if (field.control == Control::Length) {
        return text->ends_with('%') ? Json(*text) : Json(parseLengthValue(*text).value());
      }
      if (field.control == Control::Choice || field.control == Control::Segmented) {
        if (field.widget) {
          return field.widget->integerChoice ? Json::parse(*text) : Json(*text);
        }
        return desktopToken(field, *text);
      }
      if (text->empty() && field.control != Control::Text) {
        return nullptr;
      }
      if (field.widget && field.widget->input != WidgetField::Input::Plain) {
        return Json::parse(*text);
      }
      return *text;
    }
    const auto n = field.control == Control::OptionalStepper ? std::get<std::optional<int>>(value)
                                                             : std::optional(std::get<int>(value));
    if (!n) {
      return nullptr;
    }
    const auto scale = divisor(field);
    return scale == 0 ? Json(*n) : Json(static_cast<double>(*n) / scale);
  }
} // namespace pollen::desktop
