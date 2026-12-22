#pragma once

#include "model/model.h"
#include "ui/builders.h"
#include "ui/item_state.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace pollen::parts {
  struct DisplayDrag {
    std::function<bool()> precise;
    std::function<void(std::optional<DisplayPosition>)> onPosition;
  };
  std::unique_ptr<Box>
  displayMap(Model& model, float width, bool editable, std::function<void()> onChange, DisplayDrag drag = {});
  std::unique_ptr<Flex> sliderControl(
      Model& model, const Setting& field, bool active, const std::function<void()>& onChange,
      const std::function<void()>& onCommit = {}
  );
  std::unique_ptr<Select>
  fontControl(const Model& model, const Setting& field, float width, bool active, std::function<void(Value)> onChange);

  inline auto text(
      std::string_view content, float size = Style::fontSizeBody, ColorRole role = ColorRole::OnSurface,
      FontWeight weight = FontWeight::Normal, int lines = 1
  ) {
    return ui::label(
        {.text = std::string(content),
         .fontSize = size,
         .fontWeight = weight,
         .color = colorSpecFromRole(role),
         .maxLines = lines}
    );
  }
  inline auto icon(std::string_view name, float size = Style::fontSizeHeader, ColorRole role = ColorRole::Primary) {
    return ui::glyph({.glyph = std::string(name), .glyphSize = size, .color = colorSpecFromRole(role)});
  }
  inline auto column(float gap = Style::spaceSm) { return ui::column({.align = FlexAlign::Stretch, .gap = gap}); }
  inline auto row(float gap = Style::spaceSm) { return ui::row({.align = FlexAlign::Center, .gap = gap}); }
  // Blend against the card fill so the pane behind it can't wash out the stroke.
  inline constexpr ColorSpec kSubtleOutline{
      .role = ColorRole::SurfaceContainerLow, .tint = ColorRole::OutlineVariant, .tintAmount = 0.16F
  };
  inline constexpr ItemStyle kCardStyle{
      .restFill = {.role = ColorRole::SurfaceContainerLow}, .restBorder = kSubtleOutline
  };
  inline auto card(float padding = Style::spaceLg, float gap = Style::spaceSm) {
    return ui::column({
        .align = FlexAlign::Stretch,
        .gap = gap,
        .padding = padding,
        .fill = kCardStyle.restFill,
        .styleRadius = Style::radiusLg,
        .border = kCardStyle.restBorder,
        .borderWidth = Style::borderWidth,
    });
  }
  // Names a section. It goes above the section's card, never inside it.
  inline auto sectionTitle(std::string_view title) {
    return text(title, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold);
  }
  // A note that has nothing to set.
  inline auto infoBox(std::string_view message) {
    auto box = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceSm,
        .padding = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
        .styleRadius = Style::radiusLg,
    });
    box->addChild(icon("info-circle", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
    auto label = text(message, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
    label->setFlexGrow(1);
    box->addChild(std::move(label));
    return box;
  }
  inline Flex& optionGroup(Flex& content, std::string_view title, std::string_view hint = {}) {
    auto section = column(Style::spaceSm);
    if (!title.empty()) {
      section->addChild(sectionTitle(title));
    }
    if (!hint.empty()) {
      section->addChild(text(hint, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    auto group = card(3, 0);
    auto& result = *group;
    section->addChild(std::move(group));
    content.addChild(std::move(section));
    return result;
  }
  inline auto button(
      std::string_view title, std::string_view glyph, std::function<void()> fn,
      ButtonVariant variant = ButtonVariant::Ghost, float height = Style::controlHeight
  ) {
    ui::ButtonProps props{
        .controlHeight = height, .variant = variant, .styleRadius = Style::radiusMd, .onClick = std::move(fn)
    };
    if (!title.empty()) {
      props.text = title;
      props.fontSize = Style::fontSizeBody;
    } else {
      // Setting the font size creates a label whose gap shifts a lone glyph off center.
      props.padding = 0;
      props.width = height;
      props.height = height;
    }
    if (!glyph.empty()) {
      props.glyph = glyph;
      props.glyphSize = title.empty() ? 18 : 14;
    }
    auto control = ui::button(std::move(props));
    control->setTabStop(true);
    return control;
  }
  // The one style for buttons that add an entry to a list or section.
  inline auto addButton(std::string_view title, std::function<void()> fn) {
    return button(title, "plus", std::move(fn), ButtonVariant::Outline, Style::controlHeightSm);
  }
  // Any number of options can be on at once; ui::segmented covers exclusive choices.
  inline auto toggleChoices(const Model& model, const Setting& field, const std::function<void(StringList)>& onChange) {
    auto group = ui::row({.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceXs, .fillWidth = true});
    const auto& stored = std::get<StringList>(model.get(field));
    for (const auto& option : field.id == "plugins.source" ? model.pluginSources : field.choices) {
      auto item = button(optionLabel(option), {}, {}, ButtonVariant::Outline, Style::controlHeightSm);
      item->setFontSize(Style::fontSizeCaption);
      item->setSelected(std::ranges::contains(stored, option));
      item->setOnClick([&model, &field, option, onChange, ptr = item.get()] {
        ptr->setSelected(!ptr->selected());
        const auto& current = std::get<StringList>(model.get(field));
        StringList next;
        for (const auto& value : field.id == "plugins.source" ? model.pluginSources : field.choices) {
          if (std::ranges::contains(current, value) != (value == option)) {
            next.push_back(value);
          }
        }
        onChange(std::move(next));
      });
      group->addChild(std::move(item));
    }
    return group;
  }
  inline auto box(ColorRole role, float w, float h, float radius = 0) {
    return ui::box({.fill = colorSpecFromRole(role), .styleRadius = radius, .width = w, .height = h});
  }
  template <class T> T* place(Node& parent, std::unique_ptr<T> child, float x, float y) {
    child->setPosition(x, y);
    auto* ptr = child.get();
    parent.addChild(std::move(child));
    return ptr;
  }
  // A solid line above a footer.
  inline auto dividerLine(float width) {
    return ui::separator({
        .color = colorSpecFromRole(ColorRole::OutlineVariant),
        .gradientEdges = false,
        .width = width,
        .height = Style::borderWidth,
    });
  }
  inline std::string selected(const Model& m, std::string_view id) { return std::get<std::string>(m.get(id)); }
  inline bool enabled(const Model& m, std::string_view id) { return std::get<bool>(m.get(id)); }
  inline std::unique_ptr<Flex>
  copyBlock(std::string_view title, std::string_view subtitle, float titleSize = Style::fontSizeTitle) {
    auto copy = column(Style::spaceXs);
    copy->addChild(text(title, titleSize, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    if (!subtitle.empty()) {
      copy->addChild(text(subtitle, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    copy->setFlexGrow(1);
    return copy;
  }

} // namespace pollen::parts
