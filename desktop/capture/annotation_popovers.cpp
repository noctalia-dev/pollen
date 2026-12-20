#include "capture/annotation_popovers.h"

#include "i18n/i18n.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/controls/segmented.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace capture {
  namespace {

    constexpr float kPanelFillAlpha = 0.9F;
    constexpr float kSwatchSize = 20.0F;
    constexpr float kSwatchGlyphSize = 12.0F;
    constexpr float kSizeLabelWidth = 26.0F;
    constexpr float kZoomLabelWidth = 40.0F;

    // Drops from its toolbar button, centered on it.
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

  std::unique_ptr<Flex> AnnotationStrokePanel::build(Actions actions) {
    auto panel = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceSm,
        .paddingV = Style::spaceMd,
        .paddingH = Style::spaceMd,
        .fill = annotationPanelFill(),
        .styleRadius = Style::radiusXl,
        .border = colorSpecFromRole(ColorRole::OutlineVariant),
        .borderWidth = Style::borderWidth,
        .visible = false,
        .participatesInLayout = false,
    });

    auto swatches = ui::row({.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm});
    for (std::size_t i = 0; i < kAnnotationSwatches.size(); ++i) {
      const AnnotationColor color = kAnnotationSwatches[i].color;
      m_swatches[i] = static_cast<Button*>(swatches->addChild(
          ui::button({
              .glyph = std::string("check"),
              .glyphSize = kSwatchGlyphSize,
              .customPalette = annotationSwatchPalette(color),
              .tooltip = i18n::tr(kAnnotationSwatches[i].tooltipKey),
              .minWidth = kSwatchSize,
              .minHeight = kSwatchSize,
              .maxWidth = kSwatchSize,
              .maxHeight = kSwatchSize,
              .padding = 0.0F,
              .styleRadius = Style::radiusSm,
              .width = kSwatchSize,
              .height = kSwatchSize,
              .onClick = [setColor = actions.setColor, color] { setColor(color); },
          })
      ));
    }
    m_swatchRow = static_cast<Flex*>(panel->addChild(std::move(swatches)));

    // S / M / L on the left, the pixel stepper for anything in between on the right.
    auto sizes = ui::row({.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm});
    m_sizePresets = static_cast<Segmented*>(sizes->addChild(
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = "S", .glyph = {}, .tooltip = i18n::tr("bar.annotate.size-small")},
                    {.label = "M", .glyph = {}, .tooltip = i18n::tr("bar.annotate.size-medium")},
                    {.label = "L", .glyph = {}, .tooltip = i18n::tr("bar.annotate.size-large")},
                },
            .selectedIndex = kDefaultAnnotationSizePreset,
            .fontSize = Style::fontSizeCaption,
            .compact = true,
            .onChange = [this, applySizePreset = std::move(actions.applySizePreset)](std::size_t index) {
              if (!m_syncingSizePreset) {
                applySizePreset(index);
              }
            },
        })
    ));

    auto stepper = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs});
    stepper->addChild(
        ui::button({
            .glyph = std::string("minus"),
            .variant = ButtonVariant::Ghost,
            .tooltip = i18n::tr("bar.annotate.size-decrease"),
            .onClick = [adjustWidth = actions.adjustWidth] { adjustWidth(-1.0); },
        })
    );
    m_sizeLabel = static_cast<Label*>(stepper->addChild(
        ui::label({
            .fontSize = Style::fontSizeCaption,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .minWidth = kSizeLabelWidth,
            .textAlign = TextAlign::Center,
        })
    ));
    stepper->addChild(
        ui::button({
            .glyph = std::string("plus"),
            .variant = ButtonVariant::Ghost,
            .tooltip = i18n::tr("bar.annotate.size-increase"),
            .onClick = [adjustWidth = std::move(actions.adjustWidth)] { adjustWidth(1.0); },
        })
    );
    sizes->addChild(std::move(stepper));
    panel->addChild(std::move(sizes));

    m_panel = panel.get();
    return panel;
  }

  void AnnotationStrokePanel::refresh(const AnnotationToolState& tools, bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    bool needsLayout = showAnnotationNode(m_panel, open);
    needsLayout = showAnnotationNode(m_swatchRow, annotationToolUsesColor(tools.tool)) || needsLayout;

    const std::size_t index = annotationToolIndex(tools.tool);
    if (m_sizeLabel != nullptr) {
      m_sizeLabel->setText(std::format("{}", static_cast<int>(std::lround(tools.width[index]))));
    }
    if (m_sizePresets != nullptr && annotationToolUsesSize(tools.tool)) {
      // setSelectedIndex fires onChange, which would snap a fine-tuned width back to a preset.
      m_syncingSizePreset = true;
      m_sizePresets->setSelectedIndex(nearestAnnotationSizePreset(tools, tools.tool));
      m_syncingSizePreset = false;
    }

    // The tick moves between swatches, and a button laid out while its glyph was empty keeps a
    // zero-sized glyph box, which parks the mark in a corner. Relayout when the mark moves.
    int marked = -1;
    for (std::size_t i = 0; i < kAnnotationSwatches.size(); ++i) {
      if (tools.color[index] == kAnnotationSwatches[i].color) {
        marked = static_cast<int>(i);
        break;
      }
    }
    if (marked != m_markedSwatch) {
      for (std::size_t i = 0; i < kAnnotationSwatches.size(); ++i) {
        Button* swatch = m_swatches[i];
        if (swatch == nullptr || swatch->glyph() == nullptr) {
          continue;
        }
        const bool current = static_cast<int>(i) == marked;
        swatch->setSelected(current);
        if (current) {
          swatch->setGlyph("check");
        } else {
          swatch->glyph()->setCodepoint(0);
        }
      }
      m_markedSwatch = marked;
      needsLayout = true;
    }

    // The surface does not lay out the overlay scene itself; a new size label marks the panel
    // layout-dirty and only a panel relayout re-centers it.
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void
  AnnotationStrokePanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

  std::unique_ptr<Flex> AnnotationZoomPanel::build(Actions actions) {
    auto panel = popoverRow();
    addGhostButton(*panel, "zoom-out", "bar.annotate.zoom-out", std::move(actions.zoomOut));
    m_label = static_cast<Label*>(panel->addChild(
        ui::label({
            .fontSize = Style::fontSizeCaption,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .minWidth = kZoomLabelWidth,
            .textAlign = TextAlign::Center,
        })
    ));
    addGhostButton(*panel, "zoom-in", "bar.annotate.zoom-in", std::move(actions.zoomIn));
    addGhostButton(*panel, "zoom-reset", "bar.annotate.zoom-reset", std::move(actions.reset));
    m_panel = panel.get();
    return panel;
  }

  void AnnotationZoomPanel::refresh(double zoom, bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    const bool needsLayout = showAnnotationNode(m_panel, open);
    if (m_label != nullptr) {
      // Percent of the fitted view, the size the editor opens at.
      m_label->setText(std::format("{}%", std::lround(zoom * 100.0)));
    }
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void
  AnnotationZoomPanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

  std::unique_ptr<Flex> AnnotationCapturePanel::build(Actions actions) {
    auto panel = popoverRow();
    addGhostButton(*panel, "screenshot", "bar.annotate.capture-new-region", std::move(actions.captureRegion));
    addGhostButton(*panel, "app-window", "bar.annotate.capture-window", std::move(actions.captureWindow));
    m_panel = panel.get();
    return panel;
  }

  void AnnotationCapturePanel::refresh(bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    const bool needsLayout = showAnnotationNode(m_panel, open);
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void
  AnnotationCapturePanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

} // namespace capture
