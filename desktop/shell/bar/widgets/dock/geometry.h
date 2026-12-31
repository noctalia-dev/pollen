#pragma once

#include "render/animation/animation.h"
#include "render/core/mat3.h"
#include "shell/bar/widgets/dock/options.h"

#include <optional>
#include <span>

struct WidgetBackgroundSpec;
class Node;
struct InputRect;

namespace shell::dock {
  InputRect visibleIconBounds(const Node& icon);

  struct Metrics {
    float cross;
    float icon;
    float pitch;
    float pad; // how far the lens may push icons past the ends of their run
    int outset;
    bool magnified;
    bool operator==(const Metrics&) const = default;
  };

  Metrics metrics(
      const DockWidgetOptions& options, float thickness, float scale, float backgroundFraction,
      const WidgetBackgroundSpec& background
  );

  struct HeaderLayout {
    float overhang; // distance from the input area's start to the capsule
    float main;
    float cross;
    float length;
  };
  HeaderLayout headerLayout(
      pollen::desktop::ipc::dock::WorkspaceLabelPlacement placement, bool badge, float mainSize, float crossSize,
      float cross, float gap
  );

  constexpr float kActiveGroupBorder = 2;

  struct Mark {
    float thickness;
    float inset; // from the edge of the dock
  };

  // Places activity marks between the icon and the edge, clear of a workspace group's border.
  Mark mark(const Metrics& size, bool grouped);

  struct LensItem {
    float center = 0;
    SpringState zoom{1};
    float shift = 0;
  };

  // Returns true until all icons have reached their target size.
  bool animateRun(
      std::span<LensItem> run, const Metrics& size, std::optional<float> pointer, float peak, const SpringStep& step
  );

  struct SpanState {
    float start;
    float length;
    float opacity;
  };
  SpanState interpolateSpan(std::optional<SpanState> from, SpanState target, float progress);

  enum class PreviewFlow { Rows, ColumnsFromLeft, ColumnsFromRight };

  struct PreviewGrid {
    static constexpr float headerHeight = 36.F;
    PreviewFlow flow;
    std::size_t count;
    std::size_t columns;
    float cardWidth;
    float cardHeight;
    float contentHeight;
    float width;
    float height;

    Vec2 position(std::size_t index) const;
  };

  PreviewGrid previewGrid(
      std::size_t count, float width, float height, float aspect, pollen::desktop::ipc::dock::PreviewSize size,
      PreviewFlow flow = PreviewFlow::Rows
  );

  struct Viewport {
    float width;
    float button;
    bool collapsed;
    float limit;
  };
  Viewport viewport(float natural, float available, float pitch);
} // namespace shell::dock
