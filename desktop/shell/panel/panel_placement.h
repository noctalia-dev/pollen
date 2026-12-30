#pragma once

#include "config/config_types.h"
#include "wayland/surface.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

enum class LayerShellLayer : std::uint32_t;

// Position names a place on the screen. Placement says whether the panel touches that edge or floats off it.
namespace panel_placement {

  // One bar on the panel's output. Pass bars in creation order, which is how the compositor stacks them.
  struct BarSlot {
    const BarConfig* config = nullptr;
    int length = 0; // main-axis extent of a bar that fits its content
    LayerShellLayer layer{};
    bool joinable = false; // on screen, or revealed for the panel
    bool reserves = false; // holds its exclusive zone now
  };

  enum class Align : std::uint8_t { Start, Center, End };

  struct Request {
    PanelPlacement placement = PanelPlacement::Floating;
    std::string position = "auto"; // one of kPanelPositions
    std::string sourceBar;
    int width = 0;
    int height = 0;
    bool fillWidth = false; // floating only
    bool fillHeight = false;
    int outputWidth = 0;
    int outputHeight = 0;
    int frame = 0; // screen frame thickness
    int gap = 0;   // between a floating panel and the edge or bar it sits by
    float radius = 0.0F;
    // Clicked point on the source bar. The panel follows it instead of its position.
    struct Point {
      float x, y;
    };
    std::optional<Point> anchor;
  };

  // Closes a gap beside an attached panel that is too narrow for the curves on both sides of it.
  struct Snap {
    // Gaps below these close. 0 leaves that side alone.
    float start = 0.0F;
    float end = 0.0F;

    // offset: gap at the start. slack: the gaps at both sides together.
    float apply(float offset, float slack) const noexcept {
      const bool toStart = offset < start;
      const bool toEnd = slack - offset < end;
      if (toStart && (!toEnd || offset <= slack - offset)) {
        return 0.0F;
      }
      return toEnd ? slack : offset;
    }
  };

  struct Placement {
    InputRect rect; // output-local
    // Bar, frame or display edge an attached panel grows from. Empty when it floats.
    std::string_view edge;
    std::string_view hostBar; // empty when the panel joins the frame or the display edge
    Align alignX = Align::Center;
    Align alignY = Align::Center;
    // Clicked point the panel centers on as its size changes, on the axis along its edge.
    std::optional<float> clickX;
    std::optional<float> clickY;
    // Applies to a card smaller than the panel, on the sides where the panel is flush.
    Snap snapX;
    Snap snapY;
    std::uint32_t anchor = 0; // LayerShellAnchor bits
    int marginTop = 0;
    int marginRight = 0;
    int marginBottom = 0;
    int marginLeft = 0;
    int exclusiveZone = 0;

    bool attached() const noexcept { return !edge.empty(); }
  };

  // `shell.panel_anchor_bar` wins, then the bar that opened the panel, then the first one on screen that shows the
  // panel's own widget, then the first one on screen.
  std::string sourceBar(
      std::span<const BarSlot> bars, const std::unordered_map<std::string, WidgetConfig>& widgets,
      std::string_view panelId, std::string_view anchorBar, std::string_view openingBar
  );

  // The views in the result borrow from `bars`.
  Placement resolve(const Request& request, std::span<const BarSlot> bars);

} // namespace panel_placement
