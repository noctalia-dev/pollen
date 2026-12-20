#include "screenshot/annotate/panels/panel_frame.h"

#include "i18n/i18n.h"
#include "render/core/color.h"
#include "render/scene/node.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/style.h"

#include <algorithm>
#include <string>
#include <utility>

namespace screenshot::annotate {
  namespace {

    constexpr float kPanelFillAlpha = 0.9F;

    // The check mark drawn on the selected swatch needs to read against the swatch itself,
    // not against the surface, so it flips with the swatch's own luminance.
    Color swatchContrast(const AnnotationColor& color) {
      return readableTextColorForBackground(rgba(color.r, color.g, color.b, 1.0F));
    }

  } // namespace

  ColorSpec annotationPanelFill() {
    Color fill = colorForRole(ColorRole::Surface);
    fill.a = kPanelFillAlpha;
    return fixedColorSpec(fill);
  }

  bool showAnnotationNode(Node* node, bool visible) {
    if (node == nullptr || node->visible() == visible) {
      return false;
    }
    node->setVisible(visible);
    node->setParticipatesInLayout(visible);
    return true;
  }

  void placeAnnotationPanel(Flex& panel, const Flex& toolbar, float x, float surfaceWidth, float surfaceHeight) {
    const float width = panel.width();
    const float height = panel.height();
    const float toolbarBottom = toolbar.y() + toolbar.height();
    const bool below = toolbar.y() + (toolbar.height() * 0.5F) <= surfaceHeight * 0.5F;

    float y = below ? toolbarBottom + Style::spaceSm : toolbar.y() - Style::spaceSm - height;
    x = std::clamp(
        x, kAnnotationPanelEdgeMargin,
        std::max(kAnnotationPanelEdgeMargin, surfaceWidth - width - kAnnotationPanelEdgeMargin)
    );
    y = std::clamp(
        y, kAnnotationPanelEdgeMargin,
        std::max(kAnnotationPanelEdgeMargin, surfaceHeight - height - kAnnotationPanelEdgeMargin)
    );
    panel.setPosition(x, y);
  }

  Button::ButtonPalette annotationSwatchPalette(const AnnotationColor& color) {
    const Color fill = rgba(color.r, color.g, color.b, 1.0F);
    Button::ButtonStateColors state{
        .bg = fixedColorSpec(fill),
        .border = colorSpecFromRole(ColorRole::OutlineVariant),
        .label = fixedColorSpec(swatchContrast(color)),
    };
    Button::ButtonPalette palette;
    palette.borderWidth = 2.0F;
    palette.normal = state;
    palette.hover = state;
    palette.hover.border = colorSpecFromRole(ColorRole::OnSurface);
    palette.pressed = state;
    palette.disabled = state;
    Button::ButtonStateColors selected = state;
    selected.border = colorSpecFromRole(ColorRole::OnSurface);
    palette.selected = selected;
    return palette;
  }

  void placePopover(Flex* panel, const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    if (panel == nullptr || anchor == nullptr) {
      return;
    }
    const float x = toolbar.x() + anchor->x() + ((anchor->width() - panel->width()) * 0.5F);
    placeAnnotationPanel(*panel, toolbar, x, surfaceWidth, surfaceHeight);
  }

  std::unique_ptr<Flex> popoverRow() {
    return ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceXs,
        .paddingV = Style::spaceSm,
        .paddingH = Style::spaceSm,
        .fill = annotationPanelFill(),
        .styleRadius = Style::radiusXl,
        .border = colorSpecFromRole(ColorRole::OutlineVariant),
        .borderWidth = Style::borderWidth,
        .visible = false,
        .participatesInLayout = false,
    });
  }

  void addGhostButton(Flex& panel, const char* glyph, const char* tooltipKey, std::function<void()> onClick) {
    panel.addChild(
        ui::button({
            .glyph = std::string(glyph),
            .variant = ButtonVariant::Ghost,
            .tooltip = i18n::tr(tooltipKey),
            .onClick = std::move(onClick),
        })
    );
  }

} // namespace screenshot::annotate
