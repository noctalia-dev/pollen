#include "ui/controls/picker_field.h"

#include "render/text/glyph_registry.h"

namespace ui {
  std::unique_ptr<Node> colorField(ColorFieldProps props) {
    std::vector<std::string> labels;
    std::vector<ColorSpec> indicators;
    std::size_t selected = 0;
    const bool hasEmpty = !props.emptyLabel.empty();
    if (hasEmpty) {
      labels.push_back(std::move(props.emptyLabel));
      indicators.push_back(clearColorSpec());
    }
    const auto role = colorRoleFromToken(props.value);
    Color start = palette.primary;
    if (!role && !props.value.empty()) {
      selected = labels.size();
      labels.emplace_back(props.value);
      indicators.push_back(tryParseHexColor(props.value, start) ? fixedColorSpec(start) : clearColorSpec());
    }
    const auto custom = labels.size();
    if (props.pick) {
      labels.push_back(std::move(props.customLabel));
      indicators.push_back(clearColorSpec());
    }
    const auto firstRole = labels.size();
    for (const auto& entry : kColorRoleTokens) {
      if (role == entry.role) {
        selected = labels.size();
        start = colorForRole(palette, entry.role);
      }
      labels.push_back(props.roleLabel(entry.token));
      indicators.push_back(colorSpecFromRole(entry.role));
    }
    const auto width = props.width ? std::optional(props.width(labels)) : std::nullopt;
    auto field = select({
        .options = std::move(labels),
        .selectedIndex = selected,
        .fontSize = Style::fontSizeCaption,
        .controlHeight = props.height,
        .optionIndicators = std::move(indicators),
        .enabled = props.enabled,
        .width = width,
        .height = props.height,
        .flexGrow = width ? 0.F : 1.F,
    });
    field->setOnSelectionChanged([ptr = field.get(), selected, start, custom, firstRole, hexOnly = props.hexOnly,
                                  hasEmpty, apply = std::move(props.apply),
                                  pick = std::move(props.pick)](std::size_t index, std::string_view label) mutable {
      if (pick && index == custom) {
        ptr->setSelectedIndexSilently(selected);
        pick(start);
        return;
      }
      selected = index;
      if (index >= firstRole) {
        const auto& entry = kColorRoleTokens[index - firstRole];
        start = colorForRole(palette, entry.role);
        apply(hexOnly ? formatRgbaHex(start) : std::string(entry.token));
      } else if (hasEmpty && index == 0) {
        start = palette.primary;
        apply({});
      } else {
        tryParseHexColor(label, start);
        apply(std::string(label));
      }
    });
    return field;
  }

  std::unique_ptr<Node> pickerField(PickerFieldProps props) {
    auto& text = props.input;
    const float height = text.controlHeight.value_or(Style::controlHeight);
    const bool enabled = text.enabled.value_or(true);
    if (props.width) {
      text.width = *props.width - height - Style::spaceSm;
    } else {
      text.flexGrow = 1.F;
      text.minLayoutWidth = 0.F;
    }
    text.height = height;
    text.font = TextFont{.size = Style::fontSizeCaption};
    auto field = input(std::move(text));
    auto open = button({
        .glyph = !props.glyph                         ? "folder"
            : GlyphRegistry::contains(field->value()) ? field->value()
                                                      : "apps",
        .glyphSize = 18.F,
        .controlHeight = height,
        .enabled = enabled,
        .variant = ButtonVariant::Outline,
        .tooltip = std::move(props.tooltip),
        .padding = 0.F,
        .styleRadius = Style::radiusMd,
        .width = height,
        .height = height,
        .onClick = [ptr = field.get(), pick = std::move(props.pick)] { pick(ptr->value()); },
    });
    open->setTabStop(true);
    if (!props.focusKey.empty()) {
      field->inputArea()->setTabFocusKey(props.focusKey);
      open->inputArea()->setTabFocusKey(props.focusKey + ".pick");
    }
    auto controls = row(
        {.align = FlexAlign::Center,
         .gap = Style::spaceSm,
         .fillWidth = !props.width,
         .flexGrow = props.width ? 0.F : 1.F}
    );
    controls->addChild(std::move(field));
    controls->addChild(std::move(open));
    return controls;
  }
} // namespace ui
