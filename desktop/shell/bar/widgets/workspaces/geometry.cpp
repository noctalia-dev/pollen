#include "shell/bar/widgets/workspaces/geometry.h"

#include "ui/style.h"

#include <algorithm>
#include <cmath>

namespace shell::workspaces {
  Metrics::Metrics(const WorkspacesWidgetOptions& options, float contentScale)
      : style(options.style), pillThickness(std::round(Style::baseGlyphSize * contentScale * options.pillScale)),
        padding(style == WorkspacesStyle::Minimal ? Style::spaceXs * contentScale : pillThickness * 0.6F),
        minInactive(pillThickness * options.inactivePillSize), minActive(pillThickness * options.activePillSize),
        dotSize(std::max(4.0F * contentScale, std::round(pillThickness * 0.28F))),
        iconSize(Style::baseGlyphSize * 0.75F * contentScale * options.pillScale),
        iconGap(Style::spaceXs * contentScale) {}

  Lengths Metrics::pillLengths(Extent text, bool showLabel, bool active, bool hasIcon, bool vertical) const {
    switch (style) {
    case WorkspacesStyle::Minimal: {
      const float length = showLabel ? std::max(pillThickness, text.width + padding * 2.0F) : pillThickness;
      return {.inactive = length, .active = length};
    }
    case WorkspacesStyle::FocusHint: {
      if (!active) {
        return {.inactive = dotSize, .active = dotSize};
      }
      if (!showLabel && !hasIcon) {
        return {.inactive = dotSize, .active = minActive};
      }
      const float textExtent = showLabel ? (vertical ? text.height : text.width) : 0.0F;
      const float iconReserve = hasIcon ? iconSize + iconGap : 0.0F;
      return {.inactive = dotSize, .active = std::max(minActive, textExtent + iconReserve + padding)};
    }
    case WorkspacesStyle::Regular:
      break;
    }
    const float labelLength = showLabel ? text.width + padding : 0.0F;
    return {.inactive = std::max(minInactive, labelLength), .active = std::max(minActive, labelLength)};
  }

  void Flow::startFromCurrent() {
    for (auto& slot : m_slots) {
      slot.fromWidth = slot.width;
      slot.fromOpacity = slot.opacity;
    }
  }

  void Flow::advance(float progress) {
    for (auto& slot : m_slots) {
      slot.width = std::lerp(slot.fromWidth, slot.targetWidth, progress);
      slot.opacity = std::lerp(slot.fromOpacity, slot.targetOpacity, progress);
    }
    place();
  }

  void Flow::finish() {
    for (auto& slot : m_slots) {
      slot.fromWidth = slot.width = slot.targetWidth;
      slot.fromOpacity = slot.opacity = slot.targetOpacity;
    }
    place();
  }

  bool Flow::moving() const {
    return std::ranges::any_of(m_slots, [](const Slot& slot) {
      return std::fabs(slot.targetX - slot.x) > 0.5F
          || std::fabs(slot.targetWidth - slot.width) > 0.5F
          || std::fabs(slot.targetOpacity - slot.opacity) > 0.01F;
    });
  }

  void Flow::place() {
    // A gap precedes an item only in proportion to how visible both it and the items before it are, so
    // gaps grow and collapse with the pills they separate. precedingProgress is the accumulated (clamped)
    // visibility of earlier items: it keeps the first visible pill from getting a leading gap.
    float cursor = 0.0F;
    float precedingProgress = 0.0F;
    for (auto& slot : m_slots) {
      const float progress = std::clamp(slot.opacity, 0.0F, 1.0F);
      slot.gapProgress = std::min(precedingProgress, progress);
      cursor += m_gap * slot.gapProgress;
      slot.x = cursor;
      cursor += slot.width;
      precedingProgress = std::min(1.0F, precedingProgress + progress);
    }
  }

  float Flow::extent() const {
    float total = 0.0F;
    for (const auto& slot : m_slots) {
      if (slot.width > 0.0F) {
        total = std::max(total, slot.x + slot.width);
      }
    }
    return total;
  }

  float Flow::targetExtent() const {
    float total = 0.0F;
    for (const auto& slot : m_slots) {
      if (slot.targetWidth > 0.0F) {
        total = std::max(total, slot.targetX + slot.targetWidth);
      }
    }
    return total;
  }
} // namespace shell::workspaces
