#include "backends/config_document.h"
#include "backends/desktop/bar_value.h"
#include "backends/desktop/bars.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pollen {
  namespace {
    using desktop::Json;
    // A dialog retains the generation it rendered, including its callbacks' field references.
    std::shared_ptr<const std::vector<Setting>> catalog = std::make_shared<const std::vector<Setting>>();

    std::optional<Setting> widgetField(const std::string& type, const Json& spec) {
      const auto key = spec.at("key").get<std::string>();
      const auto kind = spec.at("control").get<std::string>();
      if (key.empty() || key == "type" || key == "actions" || key.starts_with("actions.")) {
        return {};
      }
      const auto prefix = "widget." + type + ".";
      Setting s(prefix + key, "widget", spec.value("section", "essential"), Owner::Shell, Control::Text, std::string{});
      s.storage = Storage::Widget;
      s.widgetType = type;
      s.widgetKey = key;
      s.sectionLabel = spec.value("section_label", s.group);
      s.effects = Effect::Rebuild;
      auto metadata = std::make_shared<WidgetField>();
      metadata->label = spec.value("label", key);
      metadata->description = spec.value("description", "");
      metadata->secret = spec.value("secret", false);
      metadata->horizontalOnly = spec.value("horizontal_bar_only", false);
      const auto& visibility = lookup(spec, "visible_when");
      auto conditions = [&](const char* mode, std::vector<WidgetCondition>& out) {
        for (const auto& item : lookup(visibility, mode)) {
          out.push_back(
              {prefix + item.at("key").get<std::string>(), item.value("values", StringList{}),
               item.value("non_empty", false)}
          );
        }
      };
      conditions("any", metadata->any);
      conditions("all", metadata->all);
      if (spec.value("inherits_from_bar", false)) {
        s.inheritsFrom = (key.starts_with("background.") ? "bar.widget_" : "bar.") + key;
      }
      if (key == "font.family") {
        s.control = Control::FontFamily;
      } else if (key == "font.weight") {
        s.control = Control::FontWeight;
        s.fontFamilyFrom = prefix + "font.family";
      } else if (kind == "bool") {
        s.control = Control::Toggle;
      } else if (kind == "int" || kind == "double" || kind == "optional_double") {
        const bool optional = kind == "optional_double";
        const bool percent =
            key == "scale" || key.ends_with(".scale") || key.ends_with("_scale") || key.ends_with(".opacity");
        metadata->divisor = kind == "int" ? 0 : optional ? 1 : 100;
        const auto scale = std::max(1, metadata->divisor);
        const auto fits = [scale](double n) {
          const auto scaled = n * scale;
          return std::abs(scaled) <= std::numeric_limits<int>::max() / 2
              && (std::abs(scaled - std::round(scaled)) < 1e-6 || n == static_cast<float>(std::round(scaled) / scale));
        };
        const auto step = spec.value("step", 1. / scale);
        if (spec.contains("min")) {
          metadata->minimum = spec.at("min").get<double>();
        }
        if (spec.contains("max")) {
          metadata->maximum = spec.at("max").get<double>();
        }
        // Sliders store integral display units. Preserve unbounded or finer precision plugin numbers as text.
        if (!metadata->minimum
            || !metadata->maximum
            || !fits(*metadata->minimum)
            || !fits(*metadata->maximum)
            || !fits(step)
            || !fits(spec.at("default").get<double>())) {
          metadata->input = kind == "int" ? WidgetField::Input::Integer : WidgetField::Input::Decimal;
        } else {
          s.control = optional               ? Control::OptionalStepper
              : spec.value("stepper", false) ? Control::Stepper
                                             : Control::Range;
          s.minimum = static_cast<int>(std::round(*metadata->minimum * scale));
          s.maximum = static_cast<int>(std::round(*metadata->maximum * scale));
          s.step = std::max(1, static_cast<int>(std::round(step * scale)));
          s.unit = spec.value("suffix", "");
          if (scale == 100) {
            s.unit = percent ? "%" : key.starts_with("background.") ? " × 0.01 px" : " × 0.01";
          }
        }
      } else if (kind == "select") {
        s.control = spec.value("segmented", false) ? Control::Segmented : Control::Choice;
        metadata->integerChoice = spec.value("integer_value", false);
      } else if (kind == "color") {
        s.control = Control::Color;
        metadata->customColor = spec.value("allow_custom_color", true);
      } else if (kind == "string_list" && metadata->secret) {
        metadata->input = WidgetField::Input::SecretList;
      } else if (kind == "string_list") {
        s.control = Control::List;
        if (type == "dock" && key == "pinned") {
          s.source = ChoiceSource::Applications;
        }
      } else if (kind == "file" || kind == "folder") {
        s.path = kind == "file" ? PathKind::File : PathKind::Directory;
        metadata->extensions = spec.value("extensions", StringList{});
        for (auto& extension : metadata->extensions) {
          extension = StringUtils::toLower(extension);
          if (!extension.starts_with('.')) {
            extension.insert(0, ".");
          }
        }
      } else if (kind == "glyph") {
        s.glyph = true;
      } else if (kind == "string_map") {
        metadata->input = WidgetField::Input::StringMap;
      } else if (kind != "string") {
        return {};
      }
      metadata->dynamicChoices = spec.contains("option_source");
      if (lookup(spec, "option_source") == "outputs") {
        s.source = ChoiceSource::Outputs;
      }
      for (const auto& option : lookup(spec, "options")) {
        s.choices.push_back(option.at("value").get<std::string>());
        if (metadata->integerChoice && !Json::parse(s.choices.back(), nullptr, false).is_number_integer()) {
          return {};
        }
        metadata->labels.push_back(option.value("label", s.choices.back()));
      }
      s.widget = std::move(metadata);
      if (s.control == Control::OptionalStepper) {
        s.initial = std::optional<int>{};
      } else if (auto value = desktop::decodeBarValue(s, spec.at("default"))) {
        s.initial = std::move(*value);
      } else {
        return {};
      }
      if (!s.inheritsFrom.empty()) {
        const auto& bars = settings();
        const auto it = std::ranges::find(bars, s.inheritsFrom, &Setting::id);
        if (it == bars.end() || it->initial.index() != s.initial.index()) {
          s.inheritsFrom.clear();
        }
      }
      return s;
    }
  } // namespace

  bool WidgetField::accepts(std::string_view text) const {
    const auto value = Json::parse(text, nullptr, false);
    if (input == Input::StringMap || input == Input::SecretList) {
      return (input == Input::StringMap ? value.is_object() : value.is_array())
          && std::ranges::all_of(value, &Json::is_string);
    }
    return (input == Input::Integer ? value.is_number_integer() : value.is_number())
        && (!minimum || value >= *minimum)
        && (!maximum || value <= *maximum);
  }

  std::shared_ptr<const std::vector<Setting>> widgetCatalog() { return catalog; }
  const std::vector<Setting>& widgetSettings() { return *catalog; }

  void desktop::loadWidgetCatalog(Model& model, const Json& types) {
    auto fields = std::make_shared<std::vector<Setting>>();
    model.widgetTypes.clear();
    for (const auto& type : types) {
      const auto& id = lookup(type, "type");
      if (!id.is_string()
          || id.get_ref<const std::string&>().empty()
          || !lookup(type, "fields").is_array()
          || (type.contains("label") && !type.at("label").is_string())
          || (type.contains("icon") && !type.at("icon").is_string())) {
        continue;
      }
      const auto& name = id.get_ref<const std::string&>();
      const auto& caps = lookup(type, "capabilities");
      model.widgetTypes.push_back(
          {name, type.value("label", name), type.value("icon", "apps"), lookup(caps, "text") == true,
           lookup(caps, "icon") == true, lookup(caps, "actions") == true}
      );
      for (const auto& spec : type.at("fields")) {
        try {
          if (auto field = widgetField(name, spec)) {
            fields->push_back(std::move(*field));
          }
        } catch (const Json::exception&) {
          // A malformed plugin field must not hide the rest of its widget.
          continue;
        }
      }
    }
    catalog = std::move(fields);
  }
} // namespace pollen
