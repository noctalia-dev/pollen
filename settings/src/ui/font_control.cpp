#include "i18n/i18n.h"
#include "render/text/font_weight_catalog.h"
#include "render/text/system_font.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <pango/pangocairo.h>

namespace pollen::parts {
  namespace {
    const StringList& fontFamilies() {
      static const auto families = [] {
        PangoFontFamily** fonts = nullptr;
        int count = 0;
        pango_font_map_list_families(pango_cairo_font_map_get_default(), &fonts, &count);
        StringList names;
        for (int i = 0; i < count; ++i) {
          names.emplace_back(pango_font_family_get_name(fonts[i]));
        }
        g_free(fonts);
        std::ranges::sort(names, {}, [](const auto& name) { return StringUtils::toLower(name); });
        return names;
      }();
      return families;
    }

    // Follows the family's fallback chain; the root resolves an empty value to the system font.
    std::string effectiveFamily(const Model& model, const Setting& family) {
      const auto value = selected(model, family.id);
      if (family.inheritsFrom.empty()) {
        return ::text::resolveFontFamily(value);
      }
      return value.empty() ? effectiveFamily(model, setting(family.inheritsFrom)) : value;
    }
  } // namespace

  std::unique_ptr<Select>
  fontControl(const Model& model, const Setting& field, float width, bool active, std::function<void(Value)> onChange) {
    const auto& current = model.get(field);
    StringList labels;
    std::vector<Value> values;
    if (field.control == Control::FontFamily) {
      labels.push_back(i18n::tr(field.emptyLabelKey.empty() ? "settings.controls.inherit" : field.emptyLabelKey));
      values.emplace_back(std::string{});
      const auto& family = std::get<std::string>(current);
      if (!family.empty() && !std::ranges::contains(fontFamilies(), family)) {
        labels.push_back(family);
        values.emplace_back(family);
      }
      for (const auto& name : fontFamilies()) {
        labels.push_back(name);
        values.emplace_back(name);
      }
    } else {
      const bool widget = field.storage == Storage::Widget;
      if (widget) {
        labels.push_back(i18n::tr("settings.controls.inherit"));
        values.emplace_back(std::string{});
      }
      auto weights = ::text::availableLabelFontWeights(effectiveFamily(model, setting(field.fontFamilyFrom)));
      const auto currentWeight = widget ? std::get<std::string>(current) : std::to_string(std::get<int>(current));
      for (const auto weight : weights) {
        const auto n = static_cast<int>(weight);
        const auto key = std::to_string(n);
        labels.push_back(i18n::tr("settings.controls.font-weights." + key));
        values.push_back(widget ? Value(key) : Value(n));
      }
      if (!std::ranges::contains(values, current)) {
        labels.push_back(i18n::tr("settings.controls.font-weights." + currentWeight));
        values.push_back(current);
      }
    }
    const auto index = static_cast<std::size_t>(std::ranges::find(values, current) - values.begin());
    return ui::select({
        .options = std::move(labels),
        .selectedIndex = index,
        .fontSize = Style::fontSizeCaption,
        .enabled = active,
        .width = width,
        .height = Style::controlHeight,
        .onSelectionChanged = [values = std::move(values),
                               onChange = std::move(onChange)](std::size_t i, std::string_view) {
          onChange(values.at(i));
        },
    });
  }
} // namespace pollen::parts
