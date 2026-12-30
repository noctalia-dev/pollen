#include "ui/controls/split_button.h"

#include "ui/builders.h"
#include "ui/style.h"

#include <utility>

std::unique_ptr<Button> ui::splitDetails(SplitDetailsProps props) {
  const bool rtl = Style::rtl();
  const float scale = props.scale;
  const float width = Style::controlHeightSm * scale;
  const auto fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
  auto colors = Button::surfacePalette(fill);
  colors.disabled.bg = fill;
  auto details = ui::button({
      .out = props.out,
      .glyph = rtl ? "chevron-left" : "chevron-right",
      .glyphSize = Style::fontSizeBody * scale,
      .customPalette = colors,
      .tooltip = std::move(props.tooltip),
      .padding = 0,
      .width = width,
      .height = props.height,
      .onClick = std::move(props.onClick),
  });
  if (props.height > 0) {
    details->setControlHeight(props.height);
  }
  details->setStyleRadii(
      rtl ? Radii{Style::radiusLg, 0, 0, Style::radiusLg} : Radii{0, Style::radiusLg, Style::radiusLg, 0}, scale
  );
  const float thickness = Style::borderWidth * scale;
  const float margin = Style::spaceSm * scale;
  auto divider = ui::separator({
      .out = props.divider,
      .color = colorSpecFromRole(ColorRole::OutlineVariant),
      .thickness = thickness,
      .orientation = SeparatorOrientation::VerticalRule,
      .gradientEdges = false,
      .participatesInLayout = false,
  });
  divider->setPosition(rtl ? width - thickness : 0.0F, margin);
  divider->setHitTestVisible(false);
  details->addChild(std::move(divider));
  return details;
}

void ui::joinSplit(Renderer& renderer, Node& main, Button& details, Separator& divider, float width) {
  // Flex snaps positions but not widths to buffer pixels. Close the gap that leaves between the halves.
  const bool detailsFirst = details.x() < main.x();
  const float start = detailsFirst ? details.x() + details.width() : main.x();
  const float end = detailsFirst ? width : details.x();
  main.arrange(renderer, {.x = start, .y = main.y(), .width = end - start, .height = main.height()});
  // The inset rule overlays the join so it takes no space away from either hit target.
  divider.setSize(divider.width(), details.height() - 2 * divider.y());
  divider.layout(renderer);
  if (detailsFirst) {
    divider.setPosition(details.width() - divider.width(), divider.y());
  }
}

SplitButton::SplitButton(ui::SplitButtonProps props) : m_scale(props.scale) {
  const float scale = props.scale;
  const float height = Style::controlHeightLg * scale;
  const float gap = Style::spaceSm * scale;
  const float innerInset = props.showLabels ? gap * 0.5F : 0.0F;
  const float inset = props.showLabels ? Style::spaceXs * scale + innerInset : 0.0F;
  const bool rtl = Style::rtl();
  const auto fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
  auto colors = Button::surfacePalette(fill);
  colors.disabled.bg = fill;
  setDirection(FlexDirection::Horizontal);
  setAlign(FlexAlign::Stretch);
  setMinHeight(height);

  auto main = ui::button({
      .out = &m_action,
      .glyph = std::move(props.glyph),
      .glyphSize = Style::fontSizeHeader * scale,
      .contentAlign = props.showLabels ? ButtonContentAlign::Start : ButtonContentAlign::Center,
      .customPalette = colors,
      .paddingV = Style::spaceXs * scale,
      .paddingRight = props.onDetails && !rtl ? innerInset : inset,
      .paddingLeft = props.onDetails && rtl ? innerInset : inset,
      .gap = gap,
      .styleRadius = Style::radiusLg,
      .styleRadiusScale = scale,
      .flexGrow = 1.0F,
      .onClick = std::move(props.onClick),
      .onRightClick = std::move(props.onRightClick),
  });
  if (props.showLabels) {
    main->addChild(
        ui::column(
            {.align = FlexAlign::Stretch, .justify = FlexJustify::Center, .flexGrow = 1.0F},
            ui::label(
                {.out = &m_title,
                 .font = {.size = Style::fontSizeCaption * scale, .weight = FontWeight::SemiBold},
                 .maxLines = 1}
            ),
            ui::label(
                {.out = &m_status,
                 .font = {.size = Style::fontSizeMini * scale},
                 .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                 .maxLines = 1}
            )
        )
    );
  }
  addChild(std::move(main));
  if (!props.onDetails) {
    return;
  }

  const Radii left{Style::radiusLg, 0, 0, Style::radiusLg};
  const Radii right{0, Style::radiusLg, Style::radiusLg, 0};
  m_action->setStyleRadii(rtl ? right : left, scale);
  addChild(
      ui::splitDetails(
          {.out = &m_details,
           .divider = &m_divider,
           .scale = scale,
           .tooltip = std::move(props.detailTooltip),
           .onClick = std::move(props.onDetails)}
      )
  );
}

void SplitButton::doLayout(Renderer& renderer) {
  Flex::doLayout(renderer);
  if (m_details && m_details->visible()) {
    ui::joinSplit(renderer, *m_action, *m_details, *m_divider, width());
  }
}

void SplitButton::doArrange(Renderer& renderer, const LayoutRect& rect) { arrangeByLayout(renderer, rect); }

void SplitButton::setDetailsVisible(bool visible) {
  if (!m_details || m_details->visible() == visible) {
    return;
  }
  m_details->setVisible(visible);
  m_details->setParticipatesInLayout(visible);
  if (visible) {
    m_action->setStyleRadii(
        Style::rtl() ? Radii{0, Style::radiusLg, Style::radiusLg, 0} : Radii{Style::radiusLg, 0, 0, Style::radiusLg},
        m_scale
    );
  } else {
    m_action->setStyleRadius(Style::radiusLg, m_scale);
  }
}

void SplitButton::setLabels(std::string_view title, std::string_view status) {
  if (m_title) {
    m_title->setText(title);
    m_status->setText(status);
    m_status->setVisible(!status.empty());
  }
}

void SplitButton::setState(bool enabled, bool selected, float surfaceOpacity) {
  selected = enabled && selected;
  if (m_title && (m_action->enabled() != enabled || m_action->selected() != selected)) {
    auto ink = colorSpecFromRole(ColorRole::OnSurface);
    if (!enabled) {
      ink = disabledColor(ink, Style::disabledAlpha);
    }
    m_title->setColor(ink);
    m_status->setColor(enabled && !selected ? colorSpecFromRole(ColorRole::OnSurfaceVariant) : ink);
  }
  m_action->setEnabled(enabled);
  m_action->setSelected(selected);
  m_action->setSurfaceOpacity(surfaceOpacity);
  if (m_details) {
    m_details->setSelected(selected);
    m_details->setSurfaceOpacity(surfaceOpacity);
  }
}

std::unique_ptr<SplitButton> ui::splitButton(SplitButtonProps props) {
  auto** out = props.out;
  auto control = std::make_unique<SplitButton>(std::move(props));
  if (out) {
    *out = control.get();
  }
  return control;
}
