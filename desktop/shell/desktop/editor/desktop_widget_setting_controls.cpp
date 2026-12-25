#include "shell/desktop/editor/desktop_widget_setting_controls.h"

#include "config/color_spec.h"
#include "i18n/i18n.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "system/directory_scanner.h"
#include "ui/builders.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/picker_field.h"
#include "ui/controls/slider_field.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace {

  using pollen::desktop::config::widgetSettingValueAs;
  using settings::WidgetControlKind;
  using settings::WidgetSettingSpec;
  using Specs = std::vector<WidgetSettingSpec>;

  // Focus loss can submit a field as its scene is replaced, after selection has already changed.
  struct Setting {
    DesktopWidgetsEditor& editor;
    std::string profile;
    std::string id;
    std::string key;
    bool rebuild;

    void operator()(WidgetSettingValue value, bool refreshControls = false) const {
      editor.applySettingChange(profile, id, key, std::move(value), rebuild || refreshControls);
    }
  };

  bool affectsVisibility(const Specs& specs, const std::string& key) {
    const auto matches = [&](const auto& condition) { return condition.key == key; };
    return std::ranges::any_of(specs, [&](const auto& spec) {
      return spec.visibleWhen
          && (std::ranges::any_of(spec.visibleWhen->any, matches)
              || std::ranges::any_of(spec.visibleWhen->all, matches));
    });
  }

  bool matchesCondition(const settings::WidgetSettingVisibilityCondition& condition, const WidgetSettingValue& value) {
    if (const auto* text = std::get_if<std::string>(&value)) {
      return condition.nonEmpty ? !text->empty() : std::ranges::contains(condition.values, *text);
    }
    if (const auto* items = std::get_if<std::vector<std::string>>(&value)) {
      return condition.nonEmpty && !items->empty();
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
      return std::ranges::contains(condition.values, *flag ? "true" : "false");
    }
    if (const auto number = widgetSettingValueAs<double>(value)) {
      return std::ranges::any_of(condition.values, [&](const auto& text) {
        return StringUtils::parseDotDecimal<double>(text) == number;
      });
    }
    return false;
  }

  std::unique_ptr<Node>
  numberControl(const WidgetSettingSpec& spec, const WidgetSettingValue& value, const Setting& change) {
    const auto& field = spec.schema;
    const bool integer = spec.control == WidgetControlKind::Int;
    auto min = field.minValue;
    auto max = field.maxValue;
    if (min && max && *min > *max) {
      std::swap(min, max);
    }
    const double step = std::max(integer ? 1.0 : 0.0, field.step.value_or(integer ? 1.0 : 0.0));
    const auto initial = widgetSettingValueAs<double>(value).value_or(0.0);
    if (spec.stepper && min && max) {
      return ui::stepper({
          .minValue = static_cast<int>(*min),
          .maxValue = static_cast<int>(*max),
          .step = static_cast<int>(step),
          .value = static_cast<int>(std::clamp(initial, *min, *max)),
          .valueSuffix = spec.valueSuffix,
          .flexGrow = 1.0F,
          .onValueCommitted = [change](int next) { change(static_cast<std::int64_t>(next)); },
      });
    }

    // Unbounded manifest fields have no meaningful slider domain.
    const bool bounded = min
        && max
        && *min < *max
        && std::isfinite(*max - *min)
        && (!integer || (*min >= std::numeric_limits<int>::min() && *max <= std::numeric_limits<int>::max()));
    if (bounded) {
      const bool percent = field.key == "background_opacity" && !spec.labelKey.empty();
      return ui::sliderField({
          .minValue = *min,
          .maxValue = *max,
          .step = step,
          .value = initial,
          .integerInput = integer,
          .unitsPerDisplayUnit = percent ? 0.01 : 1.0,
          .precision = integer || percent ? std::optional{0} : std::nullopt,
          .suffix = percent ? "%" : "",
          .write = [change, integer](double next) {
            if (integer) {
              change(static_cast<std::int64_t>(std::llround(next)));
            } else {
              change(next);
            }
            return true;
          },
      });
    }
    auto input = ui::input({
        .value = integer ? std::to_string(widgetSettingValueAs<std::int64_t>(value).value_or(0))
                         : StringUtils::formatDotDecimal(initial),
        .font = TextFont{.size = Style::fontSizeCaption},
        .controlHeight = Style::controlHeightSm,
        .horizontalPadding = Style::spaceXs,
        .textAlign = TextAlign::End,
        .flexGrow = 1.0F,
    });
    input->setOnChange([field = input.get()](const std::string&) {
      field->setInvalid(false);
      field->setSubmitOnFocusLoss(true);
    });
    input->setOnSubmit([input = input.get(), change, min, max, integer](const std::string& text) {
      const auto number = StringUtils::parseDotDecimal<double>(text);
      if (!number || (min && *number < *min) || (max && *number > *max)) {
        input->setInvalid(true);
        return;
      }
      std::int64_t parsed = 0;
      if (integer) {
        const auto trimmed = StringUtils::trimView(text);
        const auto* end = trimmed.data() + trimmed.size();
        const auto [ptr, error] = std::from_chars(trimmed.data(), end, parsed);
        if (error != std::errc{} || ptr != end) {
          input->setInvalid(true);
          return;
        }
      }
      input->setInvalid(false);
      input->setSubmitOnFocusLoss(false);
      if (integer) {
        change(parsed);
      } else {
        change(*number);
      }
    });
    return input;
  }

  std::unique_ptr<Node> choiceControl(const WidgetSettingSpec& spec, const std::string& value, const Setting& change) {
    std::vector<std::string> values;
    std::vector<std::string> labels;
    std::optional<std::size_t> selected;
    labels.reserve(spec.options.size());
    values.reserve(spec.options.size());
    for (const auto& option : spec.options) {
      if (option.value == value) {
        selected = labels.size();
      }
      labels.push_back(spec.literalLabels ? option.labelKey : i18n::tr(option.labelKey));
      values.push_back(option.value);
    }
    auto select = [change, values = std::move(values)](std::size_t index) { change(values.at(index)); };
    if (spec.segmented && selected) {
      std::vector<ui::SegmentedOption> options;
      options.reserve(labels.size());
      for (auto& label : labels) {
        options.push_back({.label = std::move(label)});
      }
      return ui::segmented({
          .options = std::move(options),
          .selectedIndex = selected,
          .compact = true,
          .onChange = std::move(select),
      });
    }
    // A font installed on a different machine remains visible until the user replaces it.
    return ui::select({
        .options = std::move(labels),
        .selectedIndex = selected,
        .clearSelection = !selected,
        .placeholder = value,
        .controlHeight = Style::controlHeightSm,
        .flexGrow = 1.0F,
        .onSelectionChanged = [select = std::move(select)](std::size_t index, std::string_view) { select(index); },
    });
  }

  std::unique_ptr<Node> colorControl(const WidgetSettingSpec& spec, const std::string& value, const Setting& change) {
    ui::ColorFieldProps props{
        .value = value,
        .customLabel = i18n::tr("desktop-widgets.editor.settings.custom-color"),
        .roleLabel =
            [](std::string_view token) { return i18n::tr("settings.controls.colors." + i18n::keySegment(token)); },
        .height = Style::controlHeightSm,
        .apply = [change](const std::string& color) { change(color, true); },
    };
    if (std::get<std::string>(spec.schema.defaultValue).empty()) {
      props.emptyLabel = i18n::tr("settings.widgets.options.default");
    }
    if (spec.allowCustomColor) {
      props.pick = [change, value](Color) { change.editor.chooseColor(change.key, value); };
    }
    return ui::colorField(std::move(props));
  }

  std::unique_ptr<Node>
  textControl(const WidgetSettingSpec& spec, const std::string& value, const Setting& change, bool sticker) {
    if (sticker && change.key == "image_path") {
      return ui::button({
          .text = i18n::tr("desktop-widgets.editor.settings.change-image"),
          .controlHeight = Style::controlHeightSm,
          .onClick = [change] {
            change.editor.choosePath(
                change.key,
                {
                    .title = i18n::tr("desktop-widgets.editor.dialogs.select-sticker-image"),
                    .extensions = DirectoryScanner::imageExtensionFilter(true),
                }
            );
          },
      });
    }
    ui::InputProps input{
        .value = value,
        .controlHeight = Style::controlHeightSm,
        .passwordMode = spec.secret,
        .minLayoutWidth = 0.F,
        .flexGrow = 1.F,
    };
    if (change.rebuild) {
      input.configure = [change](Input& control) {
        control.setSubmitOnEnter(true);
        control.setOnChange([field = &control](const std::string&) { field->setSubmitOnFocusLoss(true); });
        control.setOnSubmit([change, field = &control](const std::string& text) {
          field->setSubmitOnFocusLoss(false);
          change(text);
        });
      };
    } else {
      input.onChange = [change](const std::string& text) { change(text); };
    }
    const bool glyph = spec.control == WidgetControlKind::Glyph;
    const bool folder = spec.control == WidgetControlKind::Folder;
    if (!glyph && !folder && spec.control != WidgetControlKind::File) {
      return ui::input(std::move(input));
    }
    input.placeholder = i18n::tr(
        glyph        ? "settings.picker.glyph.name"
            : folder ? "settings.picker.folder-path"
                     : "settings.picker.file-path"
    );
    return ui::pickerField({
        .input = std::move(input),
        .glyph = glyph,
        .tooltip = i18n::tr(glyph ? "settings.picker.glyph.browse" : "settings.picker.browse"),
        .pick = [change, glyph, folder, extensions = spec.extensions](const std::string& text) {
          if (glyph) {
            change.editor.chooseGlyph(change.key, text);
            return;
          }
          const std::filesystem::path path(text);
          change.editor.choosePath(
              change.key,
              {
                  .title = i18n::tr(
                      folder ? "settings.controls.path-browse.folder-title" : "settings.controls.path-browse.file-title"
                  ),
                  .startDirectory = folder ? path : path.parent_path(),
                  .directory = folder,
                  .extensions = extensions,
              }
          );
        },
    });
  }

  std::unique_ptr<Node> listControl(std::vector<std::string> values, const Setting& change) {
    auto list = std::make_unique<ListEditor>();
    list->setAddPlaceholder(i18n::tr("settings.controls.list.add-entry-placeholder"));
    list->setAddLabel(i18n::tr("settings.controls.list.add-entry"));
    list->setDragTooltip(i18n::tr("settings.controls.list.drag"));
    wireListEditor(*list, std::move(values), [change](const auto& items) { change(items, true); });
    return list;
  }

  std::unique_ptr<Node> mapControl(WidgetSettingStringMap values, const Setting& change) {
    auto map = std::make_shared<WidgetSettingStringMap>(std::move(values));
    auto rows = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm, .fillWidth = true});
    std::vector<std::string> keys;
    keys.reserve(map->size());
    for (const auto& [key, value] : *map) {
      keys.push_back(key);
    }
    std::ranges::sort(keys);
    const auto keyHint = i18n::tr("settings.widgets.map-placeholders.key");
    const auto valueHint = i18n::tr("settings.widgets.map-placeholders.value");
    for (auto& name : keys) {
      auto key = std::make_shared<std::string>(std::move(name));
      auto input =
          ui::input({.value = *key, .placeholder = keyHint, .controlHeight = Style::controlHeightSm, .flexGrow = 1.0F});
      input->setOnChange([change, map, key, input = input.get()](const std::string& next) {
        input->setInvalid(next.empty() || (next != *key && map->contains(next)));
        if (input->invalid() || next == *key) {
          return;
        }
        auto entry = map->extract(*key);
        *key = next;
        entry.key() = next;
        map->insert(std::move(entry));
        change(*map);
      });
      rows->addChild(
          ui::row(
              {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true}, std::move(input),
              ui::input({
                  .value = map->at(*key),
                  .placeholder = valueHint,
                  .controlHeight = Style::controlHeightSm,
                  .flexGrow = 1.0F,
                  .onChange =
                      [change, map, key](const std::string& text) {
                        map->at(*key) = text;
                        change(*map);
                      },
              }),
              ui::button({
                  .glyph = "close",
                  .controlHeight = Style::controlHeightSm,
                  .variant = ButtonVariant::Ghost,
                  .onClick = [change, map, key] {
                    map->erase(*key);
                    change(*map, true);
                  },
              })
          )
      );
    }
    auto key = ui::input({.placeholder = keyHint, .controlHeight = Style::controlHeightSm, .flexGrow = 1.0F});
    auto value = ui::input({.placeholder = valueHint, .controlHeight = Style::controlHeightSm, .flexGrow = 1.0F});
    const auto add = [change, map, key = key.get(), value = value.get()] {
      if (key->value().empty() || !map->emplace(key->value(), value->value()).second) {
        key->setInvalid(true);
        return;
      }
      change(*map, true);
    };
    key->setOnChange([field = key.get()](const std::string&) { field->setInvalid(false); });
    value->setOnSubmit([add](const std::string&) { add(); });
    rows->addChild(
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true}, std::move(key), std::move(value),
            ui::button(
                {.glyph = "plus",
                 .controlHeight = Style::controlHeightSm,
                 .variant = ButtonVariant::Ghost,
                 .onClick = add}
            )
        )
    );
    return rows;
  }

  std::unique_ptr<Node>
  makeControl(const WidgetSettingSpec& spec, const WidgetSettingValue& value, const Setting& change, bool sticker) {
    switch (spec.control) {
    case WidgetControlKind::Bool:
      return ui::toggle({.checked = widgetSettingValueAs<bool>(value).value_or(false), .onChange = [change](bool next) {
                           change(next);
                         }});
    case WidgetControlKind::Int:
    case WidgetControlKind::Double:
      return numberControl(spec, value, change);
    case WidgetControlKind::StringList:
      return listControl(
          widgetSettingValueAs<std::vector<std::string>>(value).value_or(std::vector<std::string>{}), change
      );
    case WidgetControlKind::StringMap:
      return mapControl(widgetSettingValueAs<WidgetSettingStringMap>(value).value_or(WidgetSettingStringMap{}), change);
    case WidgetControlKind::String:
    case WidgetControlKind::File:
    case WidgetControlKind::Folder:
    case WidgetControlKind::Glyph:
      return textControl(spec, widgetSettingValueAs<std::string>(value).value_or(""), change, sticker);
    case WidgetControlKind::Select:
      return choiceControl(spec, widgetSettingValueAs<std::string>(value).value_or(""), change);
    case WidgetControlKind::ColorSpec:
      return colorControl(spec, widgetSettingValueAs<std::string>(value).value_or(""), change);
    }
    std::unreachable();
  }

} // namespace

Flex& desktop_widgets::addHeading(Flex& content, std::string title) {
  Flex* heading = nullptr;
  content.addChild(
      ui::row(
          {.out = &heading, .align = FlexAlign::Center, .paddingH = Style::spaceXs, .fillWidth = true},
          ui::label(
              {.text = std::move(title),
               .font = {.size = Style::fontSizeBody, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .minWidth = 0.0F,
               .ellipsize = TextEllipsize::End,
               .flexGrow = 1.0F}
          )
      )
  );
  return *heading;
}

Flex& desktop_widgets::addCard(Flex& content) {
  Flex* card = nullptr;
  content.addChild(
      ui::column(
          {.out = &card,
           .align = FlexAlign::Stretch,
           .gap = Style::spaceSm,
           .padding = Style::spaceMd,
           .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
           .styleRadius = Style::radiusLg,
           .fillWidth = true}
      )
  );
  return *card;
}

bool desktop_widgets::addSettingControls(
    Flex& content, const DesktopWidgetState& state, DesktopWidgetsEditor& editor, bool compact
) {
  const auto widget = desktop_settings::desktopWidgetSettingSpecs(state.type);
  const auto background = desktop_settings::commonDesktopWidgetSettingSpecs(state.type);
  const auto matches = [&](const auto& condition) {
    if (const auto it = state.settings.find(condition.key); it != state.settings.end()) {
      return matchesCondition(condition, it->second);
    }
    for (const auto* specs : {&widget, &background}) {
      for (const auto& spec : *specs) {
        if (spec.schema.key == condition.key) {
          return matchesCondition(condition, spec.schema.defaultValue);
        }
      }
    }
    return false;
  };

  std::vector<std::string_view> groups;
  for (const auto& spec : widget) {
    if (!std::ranges::contains(groups, spec.group)) {
      groups.emplace_back(spec.group);
    }
  }
  const auto addSection = [&](std::string_view group) {
    const bool common = group.empty();
    const auto& specs = common ? background : widget;
    Flex* heading = nullptr;
    Flex* card = nullptr;
    for (const auto& spec : specs) {
      if (!common && spec.group != group) {
        continue;
      }
      const auto& when = spec.visibleWhen;
      if (when
          && (!std::ranges::all_of(when->all, matches)
              || (!when->any.empty() && !std::ranges::any_of(when->any, matches)))) {
        continue;
      }
      if (!heading) {
        auto title = common              ? i18n::tr("desktop-widgets.editor.settings.background-section")
            : !spec.literalGroup.empty() ? spec.literalGroup
                                         : i18n::tr("settings.entities.widget.settings.groups." + spec.group);
        heading = &addHeading(content, std::move(title));
      }
      const auto& key = spec.schema.key;
      const auto it = state.settings.find(key);
      const auto& value = it == state.settings.end() ? spec.schema.defaultValue : it->second;
      const Setting change{
          editor, editor.snapshot().activeProfile, state.id, key,
          affectsVisibility(widget, key) || affectsVisibility(background, key)
      };
      auto control = makeControl(spec, value, change, state.type == "sticker");
      if (common && key == "background") {
        heading->addChild(std::move(control));
        continue;
      }
      if (!card) {
        card = &addCard(content);
      }
      const bool stacked = spec.control == WidgetControlKind::StringList
          || spec.control == WidgetControlKind::StringMap
          || (compact && spec.control != WidgetControlKind::Bool);
      auto label = ui::label({
          .text = spec.literalLabel.empty() ? i18n::tr(spec.labelKey) : spec.literalLabel,
          .font = {.size = Style::fontSizeCaption},
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .minWidth = 0.0F,
          .ellipsize = TextEllipsize::End,
          .flexGrow = stacked ? 0.0F : 1.0F,
          .configure = [&spec](Label& caption) {
            if (!spec.literalDescription.empty()) {
              caption.setTooltip(spec.literalDescription);
            }
          },
      });
      if (stacked) {
        control->setFlexGrow(0.0F);
        card->addChild(
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceXs, .fillWidth = true}, std::move(label),
                std::move(control)
            )
        );
      } else {
        const float width = spec.control == WidgetControlKind::Bool ? 44.0F
            : spec.control == WidgetControlKind::ColorSpec          ? 160.0F
                                                                    : 190.0F;
        card->addChild(
            ui::row(
                {.align = FlexAlign::Center,
                 .gap = Style::spaceSm,
                 .minHeight = Style::controlHeightSm,
                 .fillWidth = true},
                std::move(label),
                ui::row({.align = FlexAlign::Center, .justify = FlexJustify::End, .width = width}, std::move(control))
            )
        );
      }
    }
  };
  for (auto group : groups) {
    addSection(group);
  }
  addSection({});
  return !widget.empty() || !background.empty();
}
