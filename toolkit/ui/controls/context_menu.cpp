#include "ui/controls/context_menu.h"

#include "core/ui_phase.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/item_state.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <ranges>

namespace {

  constexpr float kMenuPadding = 6.0F;
  constexpr float kItemHeight = Style::controlHeightSm;
  constexpr float kVisualSize = 20.F;
  constexpr float kSeparatorHeight = 10.0F;
  constexpr float kItemGap = 0.0F;
  constexpr float kCompactMenuPadding = 4.0F;
  constexpr float kCompactSeparatorHeight = 6.0F;
  float menuFontSize(bool bodyText) noexcept { return bodyText ? Style::fontSizeBody : Style::fontSizeCaption; }
  float menuGlyphSize(bool bodyText) noexcept { return menuFontSize(bodyText) - 1.0F; }
  // Leading check/radio and glyph columns: the glyph plus a small gap before the label (or leading visual).
  float toggleSlotWidth(bool bodyText) noexcept { return menuGlyphSize(bodyText) + Style::spaceXs; }

  float safeScale(float scale) noexcept { return std::max(0.1F, scale); }

  struct MenuMetrics {
    float padding;
    float itemHeight;
    float separatorHeight;
  };

  MenuMetrics menuMetrics(bool compact, float scale) noexcept {
    if (compact) {
      return {
          kCompactMenuPadding * scale, ContextMenuControl::kCompactItemHeight * scale, kCompactSeparatorHeight * scale
      };
    }
    return {kMenuPadding * scale, kItemHeight * scale, kSeparatorHeight * scale};
  }

  bool hasShortcut(const ContextMenuControlEntry& entry) { return entry.shortcut && !entry.shortcut->empty(); }

  float submenuSlot(const ContextMenuControlEntry& entry, float scale) {
    return entry.hasSubmenu ? (14.0F + (hasShortcut(entry) ? Style::spaceSm : 0.0F)) * scale : 0.0F;
  }

  float shortcutWidth(Renderer& renderer, const ContextMenuControlEntry& entry, float fontSize) {
    return hasShortcut(entry) ? std::ceil(renderer.measureText(*entry.shortcut, {.size = fontSize}).width) : 0.0F;
  }

  bool isInteractive(const ContextMenuControlEntry& entry) {
    return entry.enabled && !entry.separator && !entry.header;
  }

  bool isChecked(const ContextMenuControlEntry& entry) { return entry.hasToggle() && entry.toggleState == 1; }

  float entryIndent(const ContextMenuControlEntry& entry, float scale) {
    return static_cast<float>(entry.indentLevel) * Style::spaceMd * scale;
  }

  // Include the gap between the leading visual and the label.
  float leadingVisualSlot(const ContextMenuControlEntry& entry, float scale, float fontSize) {
    if (entry.leadingVisual) {
      return (kVisualSize + Style::spaceSm) * scale;
    }
    if (!entry.swatchPreview.empty()) {
      ColorSwatchPreviewStrip strip;
      strip.setMetricsFromFontSize(fontSize);
      strip.setPreview(entry.swatchPreview);
      return strip.preferredWidth() + Style::spaceSm * scale;
    }
    if (entry.indicatorColor.has_value()) {
      return std::round(fontSize) + Style::spaceSm * scale;
    }
    return 0.0F;
  }

  std::string_view toggleGlyphName(const ContextMenuControlEntry& entry) {
    if (!entry.hasToggle()) {
      return "";
    }
    if (entry.toggleState == 2) {
      return "minus";
    }
    if (entry.radio) {
      return entry.toggleState == 1 ? "circle-dot" : "circle";
    }
    return entry.toggleState == 1 ? "check" : "";
  }

  bool hasGlyph(const ContextMenuControlEntry& entry) { return !entry.glyph.empty(); }

  bool anyGlyph(const std::vector<ContextMenuControlEntry>& entries) {
    return std::ranges::any_of(entries, [](const ContextMenuControlEntry& entry) {
      return !entry.separator && hasGlyph(entry);
    });
  }

  float glyphSlot(bool reserve, float scale, bool bodyText) {
    return reserve ? toggleSlotWidth(bodyText) * scale : 0.0F;
  }

  float leadingIconStart(const ContextMenuControlEntry& entry, float scale, float toggleSlot) {
    return 8.0F * scale + entryIndent(entry, scale) + toggleSlot;
  }

} // namespace

ContextMenuControl::ContextMenuControl(ContextMenuVariant variant) : Node(NodeType::Base), m_variant(variant) {}

void ContextMenuControl::setEntries(std::vector<ContextMenuControlEntry> entries) {
  m_entries = std::move(entries);
  m_highlightedIndex = initialHighlight();
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setReserveToggleSpace(bool reserve) {
  if (m_reserveToggleSpace == reserve) {
    return;
  }
  m_reserveToggleSpace = reserve;
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setMaxVisible(std::size_t maxVisible) {
  m_maxVisible = std::max<std::size_t>(1, maxVisible);
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setMenuWidth(float width) {
  m_menuWidth = std::max(1.0F, width);
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setContentScale(float scale) {
  const float clamped = safeScale(scale);
  if (m_contentScale == clamped) {
    return;
  }
  m_contentScale = clamped;
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setCompact(bool compact) {
  if (m_compact == compact) {
    return;
  }
  m_compact = compact;
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setBodyText(bool bodyText) {
  if (m_bodyText == bodyText) {
    return;
  }
  m_bodyText = bodyText;
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setSubmenuDirection(ContextSubmenuDirection direction) {
  m_submenuDirection = direction;
  m_needsRebuild = true;
  markLayoutDirty();
}

void ContextMenuControl::setClearHighlightOnLeave(bool clear) { m_clearHighlightOnLeave = clear; }

void ContextMenuControl::setOnActivate(std::function<void(const ContextMenuControlEntry&)> onActivate) {
  m_onActivate = std::move(onActivate);
}

void ContextMenuControl::setOnSubmenuOpen(
    std::function<void(const ContextMenuControlEntry&, float rowCenterY)> onSubmenuOpen
) {
  m_onSubmenuOpen = std::move(onSubmenuOpen);
}

void ContextMenuControl::setRedrawCallback(std::function<void()> redrawCallback) {
  m_redrawCallback = std::move(redrawCallback);
}

std::size_t ContextMenuControl::initialHighlight() const noexcept {
  std::size_t first = m_entries.size();
  for (std::size_t i = 0; i < std::min(m_entries.size(), m_maxVisible); ++i) {
    const auto& entry = m_entries[i];
    if (!isInteractive(entry)) {
      continue;
    }
    if (m_variant == ContextMenuVariant::Standard || isChecked(entry)) {
      return i;
    }
    first = std::min(first, i);
  }
  return first;
}

void ContextMenuControl::applyHighlightVisuals() {
  for (std::size_t i = 0; i < m_rows.size(); ++i) {
    if (m_rows[i].apply) {
      // Input modality decides the look, so a highlight restored on rebuild or seeded at open needs no origin.
      const bool focused = i == m_highlightedIndex && InputDispatcher::keyboardModality();
      m_rows[i].apply(focused, m_hoveredIndex == i);
    }
  }
}

void ContextMenuControl::setHighlightedIndex(std::size_t index) {
  if (m_entries.empty()) {
    m_highlightedIndex = 0;
    applyHighlightVisuals();
    return;
  }
  m_highlightedIndex = std::min(index, m_entries.size());
  if (m_highlightedIndex < m_entries.size() && !isInteractive(m_entries[m_highlightedIndex])) {
    const auto count = std::min(m_entries.size(), m_maxVisible);
    bool found = false;
    for (std::size_t step = 0; step < count; ++step) {
      m_highlightedIndex = (m_highlightedIndex + 1) % count;
      if (isInteractive(m_entries[m_highlightedIndex])) {
        found = true;
        break;
      }
    }
    if (!found) {
      m_highlightedIndex = m_entries.size();
    }
  }
  applyHighlightVisuals();
  if (m_redrawCallback) {
    m_redrawCallback();
  }
}

bool ContextMenuControl::moveHighlight(int delta) {
  if (m_rows.empty() || delta == 0) {
    return false;
  }
  const std::size_t count = m_rows.size();
  std::size_t idx = m_highlightedIndex < count ? m_highlightedIndex : (delta > 0 ? count - 1 : 0);
  for (std::size_t step = 0; step < count; ++step) {
    if (delta > 0) {
      idx = (idx + 1) % count;
    } else {
      idx = (idx + count - 1) % count;
    }
    if (m_rows[idx].interactive) {
      m_highlightedIndex = idx;
      applyHighlightVisuals();
      if (m_redrawCallback) {
        m_redrawCallback();
      }
      return true;
    }
  }
  return false;
}

bool ContextMenuControl::activateHighlighted() {
  if (m_highlightedIndex >= m_entries.size() || m_highlightedIndex >= m_rows.size()) {
    return false;
  }
  const ContextMenuControlEntry& entry = m_entries[m_highlightedIndex];
  if (!isInteractive(entry)) {
    return false;
  }
  if (entry.hasSubmenu) {
    if (m_onSubmenuOpen) {
      const float centerY = m_rows[m_highlightedIndex].y + m_rows[m_highlightedIndex].height * 0.5F;
      m_onSubmenuOpen(entry, centerY);
    }
    return true;
  }
  if (m_onActivate) {
    m_onActivate(entry);
  }
  return true;
}

float ContextMenuControl::rowTop(std::size_t index) const noexcept {
  return index < m_rows.size() ? m_rows[index].y : 0.0F;
}

float ContextMenuControl::rowBottom(std::size_t index) const noexcept {
  if (index >= m_rows.size()) {
    return 0.0F;
  }
  return m_rows[index].y + m_rows[index].height;
}

float ContextMenuControl::preferredHeight() const {
  return preferredHeight(m_entries, m_maxVisible, m_contentScale, m_compact);
}

float ContextMenuControl::preferredWidth(
    Renderer& renderer, const std::vector<ContextMenuControlEntry>& entries, float scale, bool reserveToggleSpace,
    bool compact, bool bodyText
) {
  scale = safeScale(scale);
  const bool reserveGlyph = anyGlyph(entries);
  const float fontSize = menuFontSize(bodyText) * scale;
  float maxRowWidth = 0.0F;
  for (const ContextMenuControlEntry& entry : entries) {
    if (entry.separator || entry.label.empty()) {
      continue;
    }
    const float toggleSlot = (reserveToggleSpace || entry.hasToggle()) ? toggleSlotWidth(bodyText) * scale : 0.0F;
    const float glyphSlotWidth = glyphSlot(reserveGlyph, scale, bodyText);
    const float leadingVisualWidth = leadingVisualSlot(entry, scale, fontSize);
    const FontWeight weight = entry.header ? FontWeight::Bold : FontWeight::Normal;
    const float textWidth = std::ceil(renderer.measureText(entry.label, {.size = fontSize, .weight = weight}).width);
    const float acceleratorWidth = shortcutWidth(renderer, entry, fontSize);
    const float acceleratorGap = acceleratorWidth > 0.0F ? Style::spaceMd * scale : 0.0F;
    const float sidePadding = 16.0F * scale + submenuSlot(entry, scale);
    maxRowWidth = std::max(
        maxRowWidth,
        textWidth
            + entryIndent(entry, scale)
            + toggleSlot
            + glyphSlotWidth
            + leadingVisualWidth
            + sidePadding
            + acceleratorWidth
            + acceleratorGap
    );
  }
  return maxRowWidth + menuMetrics(compact, scale).padding * 2.0F;
}

float ContextMenuControl::preferredHeight(
    const std::vector<ContextMenuControlEntry>& entries, std::size_t maxVisible, float scale, bool compact
) {
  scale = safeScale(scale);
  const auto [menuPadding, itemHeight, separatorHeight] = menuMetrics(compact, scale);
  const std::size_t visibleEntries = std::min(entries.size(), std::max<std::size_t>(1, maxVisible));
  if (visibleEntries == 0) {
    return menuPadding * 2.0F;
  }

  float contentHeight = 0.0F;
  for (std::size_t i = 0; i < visibleEntries; ++i) {
    contentHeight += entries[i].separator ? separatorHeight : itemHeight;
  }
  return menuPadding * 2.0F + contentHeight + kItemGap * scale * static_cast<float>(visibleEntries - 1);
}

void ContextMenuControl::doLayout(Renderer& renderer) {
  if (m_needsRebuild) {
    rebuild(renderer);
  }
  Node::doLayout(renderer);
}

void ContextMenuControl::rebuild(Renderer& renderer) {
  uiAssertNotRendering("ContextMenuControl::rebuild");
  while (!children().empty()) {
    removeChild(children().back().get());
  }

  setSize(m_menuWidth, preferredHeight());

  // No background here: the control is scrolled content, so the rounded popup card is drawn by
  // the host at the fixed viewport rect (popup_chrome::addCardBackground), otherwise the card's
  // corners scroll away with the rows.
  rebuildRows(renderer);
  m_needsRebuild = false;
}

void ContextMenuControl::rebuildRows(Renderer& renderer) {
  const float scale = m_contentScale;
  const auto [menuPadding, itemHeight, separatorHeight] = menuMetrics(m_compact, scale);
  const float itemGap = kItemGap * scale;
  const std::size_t visibleItems = std::min(m_entries.size(), m_maxVisible);
  const float rowWidth = width() - menuPadding * 2.0F;
  const bool reserveGlyph = anyGlyph(m_entries);
  const float fontSize = menuFontSize(m_bodyText) * scale;
  const float glyphSize = menuGlyphSize(m_bodyText) * scale;
  // Concentric with the container: the highlight is inset by menuPadding, so its
  // radius tracks the container radius minus that inset at any corner roundness.
  const float highlightRadius = std::max(0.0F, Style::scaledRadiusLg(scale) - menuPadding);
  float currentY = menuPadding;
  m_rows.clear();
  m_hoveredIndex.reset();
  m_rows.reserve(visibleItems);

  for (std::size_t i = 0; i < visibleItems; ++i) {
    const ContextMenuControlEntry& entry = m_entries[i];
    const bool interactive = isInteractive(entry);
    const bool separator = entry.separator;
    const float rowHeight = separator ? separatorHeight : itemHeight;
    const auto ink = entry.destructive ? ColorRole::Error : ColorRole::OnSurface;
    const auto shortcutInk = entry.destructive ? ColorRole::Error : ColorRole::OnSurfaceVariant;
    const auto paint = [dimmed = !entry.enabled && !entry.header](ColorRole role) {
      const ColorSpec color = colorSpecFromRole(role);
      return dimmed ? disabledColor(color, Style::disabledAlpha) : color;
    };

    auto row = std::make_unique<InputArea>();
    row->setFrameSize(rowWidth, rowHeight);
    row->setPosition(menuPadding, currentY);
    row->setEnabled(interactive);

    Box* rowBgPtr = nullptr;
    Label* labelPtr = nullptr;
    Label* shortcutPtr = nullptr;
    Glyph* togglePtr = nullptr;
    Glyph* iconPtr = nullptr;
    Glyph* chevronPtr = nullptr;

    const float rowCenterY = currentY + rowHeight * 0.5F;
    row->setOnClick([this, entry, rowCenterY](const InputArea::PointerData& data) {
      if (!isInteractive(entry) || data.button != BTN_LEFT) {
        return;
      }
      if (entry.hasSubmenu) {
        if (m_onSubmenuOpen) {
          m_onSubmenuOpen(entry, rowCenterY);
        }
      } else {
        if (m_onActivate) {
          m_onActivate(entry);
        }
      }
    });

    if (!entry.separator) {
      row->addChild(
          ui::box({
              .out = &rowBgPtr,
              .fill = clearColorSpec(),
              .radius = highlightRadius,
              .width = rowWidth,
              .height = rowHeight,
          })
      );

      const float toggleSlot = (m_reserveToggleSpace || entry.hasToggle()) ? toggleSlotWidth(m_bodyText) * scale : 0.0F;
      const float glyphSlotWidth = glyphSlot(reserveGlyph, scale, m_bodyText);
      const float indent = entryIndent(entry, scale);
      const std::string_view toggleGlyph = toggleGlyphName(entry);
      if (!toggleGlyph.empty()) {
        auto glyph = ui::glyph({
            .out = &togglePtr,
            .glyph = std::string(toggleGlyph),
            .glyphSize = glyphSize,
            .color = paint(ink),
        });
        glyph->measure(renderer);
        glyph->setPosition(8.0F * scale + indent, (rowHeight - glyph->height()) * 0.5F);
        row->addChild(std::move(glyph));
      }

      if (hasGlyph(entry)) {
        auto icon = ui::glyph({
            .out = &iconPtr,
            .glyph = entry.glyph,
            .glyphSize = glyphSize,
            .color = paint(ink),
        });
        icon->measure(renderer);
        icon->setPosition(leadingIconStart(entry, scale, toggleSlot), (rowHeight - icon->height()) * 0.5F);
        row->addChild(std::move(icon));
      }

      const float leadingSlot = leadingVisualSlot(entry, scale, fontSize);
      if (entry.leadingVisual) {
        const float size = kVisualSize * scale;
        if (auto visual = entry.leadingVisual(renderer, size)) {
          visual->setPosition(
              leadingIconStart(entry, scale, toggleSlot) + glyphSlotWidth, std::round((rowHeight - size) * 0.5F)
          );
          row->addChild(std::move(visual));
        }
      } else if (!entry.swatchPreview.empty()) {
        auto strip = std::make_unique<ColorSwatchPreviewStrip>();
        strip->setMetricsFromFontSize(fontSize);
        strip->setPreview(entry.swatchPreview);
        strip->setPosition(
            8.0F * scale + indent + toggleSlot + glyphSlotWidth,
            std::round((rowHeight - strip->preferredHeight()) * 0.5F)
        );
        row->addChild(std::move(strip));
      } else if (entry.indicatorColor.has_value()) {
        const float dotSize = std::round(fontSize);
        auto dot = std::make_unique<Box>();
        dot->setFill(*entry.indicatorColor);
        dot->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), 1.5F);
        dot->setFrameSize(dotSize, dotSize);
        dot->setStyleRadius(dotSize * 0.5F);
        dot->setPosition(8.0F * scale + indent + toggleSlot + glyphSlotWidth, std::round((rowHeight - dotSize) * 0.5F));
        row->addChild(std::move(dot));
      }

      const float chevronSlot = submenuSlot(entry, scale);
      const float available =
          std::max(0.0F, rowWidth - 16.0F * scale - indent - toggleSlot - glyphSlotWidth - leadingSlot - chevronSlot);
      const float naturalLabelWidth =
          std::ceil(renderer
                        .measureText(
                            entry.label,
                            {.size = fontSize, .weight = entry.header ? FontWeight::Bold : FontWeight::Normal}
                        )
                        .width);
      const float naturalGap = hasShortcut(entry) ? Style::spaceMd * scale : 0.0F;
      const float acceleratorBudget = available > naturalGap
          ? std::max((available - naturalGap) * 0.45F, available - naturalLabelWidth - naturalGap)
          : 0.0F;
      const float acceleratorWidth = std::min(acceleratorBudget, shortcutWidth(renderer, entry, fontSize));
      const float acceleratorGap = acceleratorWidth > 0.0F ? Style::spaceMd * scale : 0.0F;
      const float labelWidth = std::max(0.0F, available - acceleratorWidth - acceleratorGap);
      auto label = ui::label({
          .out = &labelPtr,
          .text = entry.label,
          .font = {.size = fontSize, .weight = entry.header ? FontWeight::Bold : FontWeight::Normal},
          .color = paint(entry.header ? ColorRole::OnSurfaceVariant : ink),
          .maxWidth = labelWidth,
          .maxLines = 1,
          .ellipsize = entry.ellipsize,
      });
      label->setVisible(labelWidth > 0.0F);
      label->measure(renderer);
      label->setPosition(
          8.0F * scale + indent + toggleSlot + glyphSlotWidth + leadingSlot, (rowHeight - label->height()) * 0.5F
      );
      row->addChild(std::move(label));

      if (acceleratorWidth > 0.0F) {
        auto shortcut = ui::label({
            .out = &shortcutPtr,
            .text = entry.shortcut,
            .font = {.size = fontSize},
            .color = paint(shortcutInk),
            .maxWidth = acceleratorWidth,
            .maxLines = 1,
            .textAlign = TextAlign::End,
        });
        shortcut->measure(renderer);
        shortcut->setPosition(
            rowWidth - 8.0F * scale - chevronSlot - shortcut->width(), (rowHeight - shortcut->height()) * 0.5F
        );
        row->addChild(std::move(shortcut));
      }

      if (entry.hasSubmenu) {
        auto chevron = ui::glyph({
            .out = &chevronPtr,
            .glyph = m_submenuDirection == ContextSubmenuDirection::Right ? "chevron-right" : "chevron-left",
            .glyphSize = glyphSize,
            .color = paint(ink),
        });
        chevron->measure(renderer);
        chevron->setPosition(rowWidth - 8.0F * scale - chevron->width(), (rowHeight - chevron->height()) * 0.5F);
        row->addChild(std::move(chevron));
      }
    } else {
      row->addChild(
          ui::box({
              .out = &rowBgPtr,
              .fill = clearColorSpec(),
              .radius = highlightRadius,
              .width = rowWidth,
              .height = rowHeight,
          })
      );

      row->addChild(
          ui::label({
              .out = &labelPtr,
              .text = "",
              .font = {.size = fontSize},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );

      const float separatorThickness = std::max(1.0F, scale);

      row->addChild(
          ui::separator({
              .orientation = SeparatorOrientation::HorizontalRule,
              .width = rowWidth,
              .height = separatorThickness,
              .configure = [rowHeight, separatorThickness](Separator& sep) {
                sep.setThickness(separatorThickness);
                sep.setPosition(0.0F, (rowHeight - separatorThickness) * 0.5F);
              },
          })
      );
    }

    RowVisual visual{
        .y = currentY,
        .height = rowHeight,
        .interactive = interactive,
    };
    if (interactive) {
      const bool chosen = m_variant == ContextMenuVariant::Picker && isChecked(entry);
      if (m_variant == ContextMenuVariant::Picker) {
        // Separate adjacent selection and hover fills without gaps in the hit targets.
        rowBgPtr->setPosition(0.0F, scale);
        rowBgPtr->setSize(rowWidth, rowHeight - 2.0F * scale);
      }
      const ItemPart parts[] = {
          {labelPtr, ink}, {togglePtr, ink}, {iconPtr, ink}, {shortcutPtr, shortcutInk}, {chevronPtr, ink}
      };
      visual.apply = [area = row.get(), rowBgPtr, parts, chosen, destructive = entry.destructive,
                      scale](bool focused, bool hovered) {
        applyItemState(
            *rowBgPtr,
            {.chosen = chosen,
             .target = focused,
             .hovered = hovered,
             .pressed = area->pressed(),
             .destructive = destructive},
            parts, {.scale = scale}
        );
      };

      row->setOnEnter([this, i](const InputArea::PointerData& /*data*/) {
        m_hoveredIndex = i;
        setHighlightedIndex(i);
      });
      row->setOnLeave([this, i] {
        if (m_hoveredIndex == i) {
          m_hoveredIndex.reset();
        }
        if (m_clearHighlightOnLeave) {
          setHighlightedIndex(m_entries.size());
          return;
        }
        applyHighlightVisuals();
        if (m_redrawCallback) {
          m_redrawCallback();
        }
      });
      row->setOnCancel([this] { applyHighlightVisuals(); });
      row->setOnPress([this, i](const InputArea::PointerData& /*data*/) { setHighlightedIndex(i); });
    }
    m_rows.push_back(std::move(visual));

    addChild(std::move(row));
    currentY += rowHeight + itemGap;
  }

  if (m_highlightedIndex != m_entries.size() && m_highlightedIndex >= m_rows.size()) {
    m_highlightedIndex = initialHighlight();
  }
  applyHighlightVisuals();
}
