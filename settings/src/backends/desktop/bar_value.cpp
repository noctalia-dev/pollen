#include "backends/desktop/bar_value.h"

#include "catalog/setting_fields.h"
#include "catalog/value_codec.h"
#include "ui/palette.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <nlohmann/json.hpp>

namespace pollen::desktop {
  namespace {
    using Json = nlohmann::json;

    std::string barToken(std::string_view label) {
      static constexpr std::pair<std::string_view, std::string_view> exceptions[]{
          {"CPU Temperature", "cpu_temp"}, {"GPU Temperature", "gpu_temp"},  {"RAM %", "ram_pct"},
          {"Swap %", "swap_pct"},          {"Disk Used %", "disk_used_pct"}, {"Disk Free %", "disk_free_pct"},
          {"Network RX", "net_rx"},        {"Network TX", "net_tx"},         {"Inside Pill", "inside"},
      };
      for (auto [name, token] : exceptions) {
        if (label == name) {
          return std::string(token);
        }
      }
      return choiceToken(label);
    }

    int divisor(const Setting& field) {
      if (fields::percentUnit(field.unit)) {
        return 100;
      }
      if (field.unit == " × 0.1 px") {
        return 10;
      }
      return field.id == "bar.capsule_radius" || field.id == "bar.capsule_padding" ? 1 : 0;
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
        if (parseLengthValue(spec)) {
          return spec;
        }
      }
      break;
    case Control::FontWeight:
      if (node.is_number_integer() && node >= 100 && node <= 1000) {
        const auto weight = node.get<int>();
        return field.storage == Storage::Widget ? Value(std::to_string(weight)) : Value(weight);
      }
      break;
    case Control::OptionalStepper:
      if (node.is_null()) {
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
      if (node.is_string()) {
        const auto it = std::ranges::find(field.choices, node.get_ref<const std::string&>(), barToken);
        if (it != field.choices.end()) {
          return *it;
        }
      }
      break;
    case Control::Color:
      if (node.is_string()) {
        const auto text = StringUtils::trimView(node.get_ref<const std::string&>());
        if (text.empty() && field.id == "bar.capsule_border") {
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
        return barToken(*text);
      }
      // An explicit empty bar capsule border disables the inherited outline.
      if (text->empty() && field.control != Control::Text && field.id != "bar.capsule_border") {
        return nullptr;
      }
      if (field.control == Control::FontWeight) {
        int weight;
        const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), weight);
        if (error != std::errc{} || end != text->data() + text->size()) {
          return nullptr;
        }
        return weight;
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
