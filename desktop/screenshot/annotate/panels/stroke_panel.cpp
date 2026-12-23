#include "screenshot/annotate/panels/stroke_panel.h"

#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "screenshot/annotate/panels/panel_frame.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/controls/segmented.h"
#include "ui/style.h"

#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace screenshot::annotate {
  namespace {

    constexpr float kSwatchSize = 20.0F;
    constexpr float kSwatchGlyphSize = 12.0F;
    constexpr float kSizeLabelWidth = 26.0F;
  } // namespace

  std::unique_ptr<Flex> StrokePanel::build(Actions actions) {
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
            .font = {.size = Style::fontSizeCaption},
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

  void StrokePanel::refresh(const AnnotationToolState& tools, bool open, Renderer* renderer) {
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

  void StrokePanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

} // namespace screenshot::annotate
