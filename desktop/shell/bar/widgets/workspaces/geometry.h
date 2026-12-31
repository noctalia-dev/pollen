#pragma once

#include "render/animation/animation.h"
#include "shell/bar/widgets/workspaces/options.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace shell::workspaces {
  struct Extent {
    float width = 0.0F;
    float height = 0.0F;
  };

  // Pill lengths along the bar.
  struct Lengths {
    float inactive = 0.0F;
    float active = 0.0F;
  };

  struct Metrics {
    Metrics(const WorkspacesWidgetOptions& options, float contentScale);

    Lengths pillLengths(Extent text, bool showLabel, bool active, bool hasIcon, bool vertical) const;

    WorkspacesStyle style;
    float pillThickness;
    float padding;
    float minInactive;
    float minActive;
    // Unfocused pills in the focus hint style.
    float dotSize;
    float iconSize;
    float iconGap;
  };

  // Where a pill is and where it is going. Widths run along the bar.
  struct Slot {
    SpringState widthState;
    SpringState opacityState;
    float targetX = 0.0F;
    float targetWidth = 0.0F;
    float targetOpacity = 0.0F;
    float x = 0.0F;
    float width = 0.0F;
    float opacity = 0.0F;
    // How far the gap before the pill has opened, from 0 to 1.
    float gapProgress = 0.0F;
  };

  // Positions the pills along the bar and moves them between two arrangements.
  class Flow {
  public:
    const Slot& operator[](std::size_t index) const { return m_slots[index]; }
    float gap() const noexcept { return m_gap; }
    void setGap(float gap) noexcept { m_gap = gap; }

    void clear() { m_slots.clear(); }
    void add(SpringState width, SpringState opacity) {
      m_slots.push_back(
          {.widthState = width,
           .opacityState = opacity,
           .width = static_cast<float>(width.value),
           .opacity = static_cast<float>(opacity.value)}
      );
    }
    void erase(std::size_t index) { m_slots.erase(m_slots.begin() + static_cast<std::ptrdiff_t>(index)); }

    // `widthOf` gives the target width by index, or nothing for a pill that hides.
    void retarget(auto&& widthOf) {
      float cursor = 0.0F;
      for (std::size_t i = 0; i < m_slots.size(); ++i) {
        const std::optional<float> width = widthOf(i);
        auto& slot = m_slots[i];
        slot.targetX = cursor;
        slot.targetWidth = width.value_or(0.0F);
        slot.targetOpacity = width.has_value() ? 1.0F : 0.0F;
        if (slot.targetWidth > 0.0F) {
          cursor += slot.targetWidth + m_gap;
        }
      }
    }
    bool advance(const SpringStep& step);
    void finish();
    bool moving() const;
    // Repositions the pills after one was erased.
    void place();

    float extent() const;
    float targetExtent() const;

  private:
    std::vector<Slot> m_slots;
    float m_gap = 0.0F;
  };
} // namespace shell::workspaces
