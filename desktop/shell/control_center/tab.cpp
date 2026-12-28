#include "shell/control_center/tab.h"

#include "dbus/upower/upower_service.h"
#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/collapsible.h"
#include "ui/controls/scroll_view.h"

#include <memory>
#include <utility>

namespace control_center {

  std::string deviceDisplayName(const UPowerDeviceInfo& info) {
    if (!info.model.empty()) {
      return info.model;
    }
    if (!info.vendor.empty()) {
      return info.vendor;
    }
    return i18n::tr("control-center.power.unknown-device");
  }

  std::unique_ptr<Button> iconButton(float scale, std::string glyph, std::function<void()> action, Button** out) {
    return ui::button(
        {.out = out,
         .glyph = std::move(glyph),
         .glyphSize = kActionGlyphSize * scale,
         .controlHeight = Style::controlHeightSm * scale,
         .variant = ButtonVariant::Ghost,
         .padding = 0,
         .styleRadius = Style::radiusMd,
         .styleRadiusScale = scale,
         .width = Style::controlHeightSm * scale,
         .height = Style::controlHeightSm * scale,
         .onClick = std::move(action)}
    );
  }

  std::unique_ptr<Flex> levelLabels(float scale, ui::LabelProps title, ui::LabelProps subtitle) {
    title.font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold};
    title.maxLines = 1;
    subtitle.font = {.size = Style::fontSizeCaption * scale};
    subtitle.color = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    subtitle.maxLines = 1;
    return ui::column(
        {.align = FlexAlign::Stretch, .gap = kCompactTextGap * scale, .flexGrow = 1.0F}, ui::label(std::move(title)),
        ui::label(std::move(subtitle))
    );
  }

  std::unique_ptr<Label> levelPercent(float scale, Label** out) {
    return ui::label(
        {.out = out,
         .text = "—",
         .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Medium},
         .minWidth = kLevelLabelWidth * scale,
         .maxLines = 1,
         .textAlign = TextAlign::End}
    );
  }

  std::unique_ptr<Slider> levelSlider(
      float scale, Slider** out, double maximum, std::function<void(double)> onChange, std::function<void()> onDragEnd
  ) {
    return ui::slider(
        {.out = out,
         .minValue = 0,
         .maxValue = maximum,
         .step = 0.01,
         .trackHeight = kSliderTrackHeight * scale,
         .thumbSize = kSliderThumbSize * scale,
         .controlHeight = Style::controlHeightSm * scale,
         .wheelAdjustEnabled = true,
         .flexGrow = 1.0F,
         .onValueChanged = std::move(onChange),
         .onDragEnd = std::move(onDragEnd)}
    );
  }

  void configureHeaderButton(Button& button, float scale) {
    button.setVariant(ButtonVariant::Ghost);
    button.setGlyphSize(kActionGlyphSize * scale);
    button.setMinWidth(Style::controlHeightSm * scale);
    button.setMinHeight(Style::controlHeightSm * scale);
    button.setPadding(Style::spaceXs * scale);
    button.setStyleRadius(Style::radiusMd, scale);
  }

  void applySectionCardStyle(Flex& card, float scale, float fillOpacity) {
    card.setFill(colorSpecFromRole(ColorRole::SurfaceContainer, fillOpacity));
    card.setStyleRadius(Style::radiusLg, scale);
    card.clearBorder();
    card.setDirection(FlexDirection::Vertical);
    card.setAlign(FlexAlign::Stretch);
    card.setGap(Style::spaceSm * scale);
    card.setPadding(Style::spaceMd * scale);
  }

  Label* addTitle(Flex& parent, const std::string& text, float scale) {
    Label* ptr = nullptr;
    auto label = ui::label({
        .out = &ptr,
        .text = text,
        .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::Bold},
        .color = colorSpecFromRole(ColorRole::OnSurface),
    });
    parent.addChild(std::move(label));
    return ptr;
  }

  std::unique_ptr<Flex> makeCardHeaderRow(const std::string& title, float scale) {
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .minHeight = Style::controlHeightSm * scale},
        ui::label({
            .text = title,
            .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
        })
    );
  }

  std::unique_ptr<Flex>
  RadioControls::create(float scale, bool powered, std::function<void(bool)> onChange, std::function<void()> onScan) {
    auto scan = iconButton(scale, "refresh", std::move(onScan), &rescan);
    scan->setTooltip(i18n::tr("control-center.connections.scan"));
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
        ui::spinner(
            {.out = &spinner,
             .color = colorSpecFromRole(ColorRole::Primary),
             .spinnerSize = Style::baseGlyphSize * scale,
             .visible = false}
        ),
        std::move(scan),
        ui::toggle(
            {.out = &power,
             .checkedImmediate = powered,
             .toggleSize = ToggleSize::Medium,
             .scale = scale,
             .onChange = std::move(onChange)}
        )
    );
  }

  void RadioControls::sync(bool powered, bool enabled, bool scanning) {
    if (!power) {
      return;
    }
    power->setChecked(powered);
    power->setEnabled(enabled);
    rescan->setEnabled(enabled && powered);
    const bool showScan = enabled && powered && scanning;
    spinner->setVisible(showScan);
    if (showScan && !spinner->spinning()) {
      spinner->start();
    } else if (!showScan && spinner->spinning()) {
      spinner->stop();
    }
  }

  std::unique_ptr<Flex> makeConnectionGroup(std::unique_ptr<Flex> header, float scale) {
    return ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale}, std::move(header));
  }

  void applyExpandableRowStyle(Collapsible& row, float scale) {
    row.setScale(scale);
    row.setHeaderPadding(0, Style::spaceSm);
    row.clearFill();
    row.clearBorder();
  }

  std::unique_ptr<Flex> makeExpandableRowHeader(float scale) {
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceMd * scale, .minHeight = Style::controlHeight * scale}
    );
  }

  std::unique_ptr<Flex> makeExpandableRowBody(float scale) {
    return ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceSm * scale,
        .configure = [scale](Flex& col) {
          const float inset = (Style::spaceSm + kActionGlyphSize + Style::spaceMd) * scale;
          const float right = (Style::spaceSm + kDisclosureWidth) * scale;
          col.setPadding(Style::spaceXs * scale, right, Style::spaceSm * scale, inset);
        },
    });
  }

  std::unique_ptr<Flex> makeExpandableRowDetail(const std::string& label, std::unique_ptr<Node> control, float scale) {
    auto row = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
        ui::label({
            .text = label,
            .font = {.size = Style::fontSizeCaption * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .flexGrow = 1.0F,
        })
    );
    row->addChild(std::move(control));
    return row;
  }

  std::unique_ptr<Button>
  makeRowActionButton(std::string text, float scale, std::function<void()> onClick, Button** out) {
    return ui::button({
        .out = out,
        .text = std::move(text),
        .font = TextFont{.size = Style::fontSizeBody * scale},
        .controlHeight = Style::controlHeightSm * scale,
        .variant = ButtonVariant::Ghost,
        .paddingV = 0,
        .paddingH = Style::spaceSm * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .onClick = std::move(onClick),
    });
  }

  std::unique_ptr<Flex> makeForgetRow(float scale, std::function<void()> onForget) {
    return ui::row(
        {.align = FlexAlign::Center, .justify = FlexJustify::End},
        makeRowActionButton(i18n::tr("control-center.connections.forget"), scale, std::move(onForget))
    );
  }

  std::unique_ptr<Flex> makeEmptyState(EmptyState state, float scale) {
    auto column = ui::column(
        {.align = FlexAlign::Center,
         .justify = FlexJustify::Center,
         .gap = Style::spaceSm * scale,
         .minHeight = 3.5F * Style::controlHeightLg * scale},
        ui::glyph(
            {.glyph = state.glyph,
             .glyphSize = Style::controlHeight * scale,
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        ),
        ui::label(
            {.text = std::move(state.title),
             .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
             .color = colorSpecFromRole(ColorRole::OnSurface),
             .textAlign = TextAlign::Center}
        )
    );
    if (!state.detail.empty()) {
      column->addChild(
          ui::label(
              {.text = std::move(state.detail),
               .font = {.size = Style::fontSizeCaption * scale},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .textAlign = TextAlign::Center}
          )
      );
    }
    if (!state.action.empty()) {
      auto button = makeRowActionButton(std::move(state.action), scale, std::move(state.onAction));
      button->setVariant(ButtonVariant::Outline);
      column->addChild(std::move(button));
    }
    return column;
  }

} // namespace control_center

std::unique_ptr<Flex> Tab::createHeaderActions() { return nullptr; }

float Tab::scrollContentHeight() const noexcept {
  const auto* scroll = sizingScroll();
  return scroll ? scroll->content()->height() : 0.0F;
}
