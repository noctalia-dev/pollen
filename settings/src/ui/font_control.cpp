#include "ui/font_control.h"

#include "dialogs/dialogs.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/fonts.h"
#include "render/text/font_family.h"
#include "render/text/font_weight_catalog.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <ranges>

namespace pollen::parts {
  namespace {
    using ::text::FontRole;

    FontRole role(const Setting& field) {
      namespace fonts = desktop::ipc::fonts;
      return field.id == fonts::id(fonts::monospace) ? FontRole::Monospace : FontRole::Interface;
    }

    auto sample(std::string_view family, float width) {
      auto label = text(i18n::tr("settings.controls.font-preview"));
      label->setFontFamily(std::string(family));
      label->setMaxWidth(width);
      return label;
    }

    Dialog fontPicker(const Setting& field, const std::string& current, const std::function<void(Value)>& choose) {
      const auto matches = [type = role(field)](std::string_view query) {
        const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
        return ::text::installedFontFamilies(type) | std::views::filter([terms](const std::string& family) {
                 if (terms.empty()) {
                   return true;
                 }
                 const auto name = StringUtils::normalizeForSearch(family);
                 return std::ranges::all_of(terms, [&](const auto& term) { return name.contains(term); });
               });
      };
      return {
          .glyph = "typography",
          .title = field.title(),
          .content = OptionContent{
              .placeholder = i18n::tr("settings.controls.font-search"),
              .empty = i18n::tr("settings.search.empty"),
              .fill =
                  [matches, current, choose](Flex& list, std::string_view query, std::size_t limit) {
                    std::size_t count = 0;
                    for (const auto& family : matches(query)) {
                      if (++count > limit) {
                        break;
                      }
                      auto preview = row();
                      preview->setMinWidth(164);
                      auto check = icon("check", 16);
                      check->setOpacity(family == current ? 1.F : 0.F);
                      preview->addChild(std::move(check));
                      preview->addChild(sample(family, 140));
                      list.addChild(
                          optionItem(family, {}, [choose, family] { choose(family); }, {}, std::move(preview))
                      );
                    }
                    return count;
                  },
              .submit =
                  [matches, choose](std::string_view query) {
                    auto results = matches(query);
                    if (!results.empty()) {
                      choose(results.front());
                    }
                  },
              .batch = 32,
          },
      };
    }
  } // namespace

  std::unique_ptr<Flex> fontFamilyControl(
      Dialogs& dialogs, const Model& model, const Setting& field, float width, bool active,
      const std::function<void(Value)>& onChange
  ) {
    const auto value = selected(model, field.id);
    const auto current = model.fontFamily(field);
    const bool local = !field.inheritsFrom.empty();
    const auto resetText = i18n::tr(local ? "settings.controls.inherit" : "settings.options.system-default");
    auto trigger = button(
        local && value.empty() ? resetText : current, "search",
        [&dialogs, &field, current, onChange] {
          dialogs.openPicker(
              [&field, current, onChange](const std::function<void()>& finish) {
                return fontPicker(field, current, [finish, onChange](Value next) {
                  finish();
                  onChange(std::move(next));
                });
              },
              field.id
          );
        },
        ButtonVariant::Outline
    );
    trigger->setMaxWidth(width - Style::controlHeightSm - Style::spaceXs);
    trigger->setEnabled(active);
    trigger->setTooltip(current);
    trigger->inputArea()->setTabFocusKey(field.id);
    auto reset =
        button("", "refresh", [onChange] { onChange(std::string{}); }, ButtonVariant::Ghost, Style::controlHeightSm);
    reset->setEnabled(active && (local ? !value.empty() : model.changed(field)));
    reset->setTooltip(resetText);
    auto line = row(Style::spaceXs);
    line->addChild(std::move(trigger));
    line->addChild(std::move(reset));
    if (!local) {
      auto choice = ui::column({.align = FlexAlign::Center, .gap = Style::spaceSm});
      choice->addChild(std::move(line));
      choice->addChild(sample(role(field) == FontRole::Monospace ? "monospace" : "", width));
      return choice;
    }
    return line;
  }

  std::unique_ptr<Select> fontWeightControl(
      const Model& model, const Setting& field, float width, bool active, std::function<void(Value)> onChange
  ) {
    const auto& current = model.get(field);
    StringList labels;
    std::vector<Value> values;
    const bool widget = field.storage == Storage::Widget;
    if (widget) {
      labels.push_back(i18n::tr("settings.controls.inherit"));
      values.emplace_back(std::string{});
    }
    auto weights = ::text::availableLabelFontWeights(model.fontFamily(setting(field.fontFamilyFrom)));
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
