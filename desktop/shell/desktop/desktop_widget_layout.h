#pragma once

#include "config/config_types.h"
#include "shell/desktop/widget_transform.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace desktop_widgets {

  inline float widgetContentScale(float baseUiScale) { return std::max(0.01F, baseUiScale); }

  inline void widgetNodeScale(const DesktopWidgetState& state, float& outScaleX, float& outScaleY) {
    outScaleX = state.flipX ? -1.0F : 1.0F;
    outScaleY = state.flipY ? -1.0F : 1.0F;
  }

  // Only xdg-output reports the compositor's post-transform, fractionally scaled logical size.
  inline bool usableOutput(const WaylandOutput& output) {
    return output.done && output.output != nullptr && output.logicalWidth > 0 && output.logicalHeight > 0;
  }

  inline float outputLogicalWidth(const WaylandOutput& output) { return static_cast<float>(output.logicalWidth); }
  inline float outputLogicalHeight(const WaylandOutput& output) { return static_cast<float>(output.logicalHeight); }

  // Live surface and wallpaper keys are connectors, not persisted hardware bindings.
  inline const std::string& outputKey(const WaylandOutput& output) { return output.connectorName; }

  inline const WaylandOutput* findOutputByKey(const WaylandConnection& wayland, const std::string& key) {
    if (!key.empty()) {
      for (const auto& output : wayland.outputs()) {
        if (usableOutput(output) && outputKey(output) == key) {
          return &output;
        }
      }
    }
    return nullptr;
  }

  namespace detail {
    inline bool outputNamesEqual(std::string_view a, std::string_view b) {
      const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
      return std::ranges::equal(a, b, {}, lower, lower);
    }

    inline bool hasIdentity(const WaylandOutput& output) {
      return !output.make.empty() || !output.model.empty() || !output.serialNumber.empty();
    }

    inline std::string_view orUnknown(std::string_view text) { return text.empty() ? "Unknown" : text; }

    // Compare the complete descriptor without splitting model names at embedded spaces.
    inline bool matchesDescriptor(std::string_view selector, const WaylandOutput& output) {
      const auto consume = [&selector](std::string_view component) {
        if (selector.size() <= component.size()
            || selector[component.size()] != ' '
            || !outputNamesEqual(selector.substr(0, component.size()), component)) {
          return false;
        }
        selector.remove_prefix(component.size() + 1);
        return true;
      };
      return hasIdentity(output)
          && consume(orUnknown(output.make))
          && consume(orUnknown(output.model))
          && outputNamesEqual(selector, orUnknown(output.serialNumber));
    }
  } // namespace detail

  inline const DesktopWidgetCanvas* findCanvas(const DesktopWidgetProfile& profile, std::string_view binding) {
    for (const auto& [name, canvas] : profile.canvases) {
      if (detail::outputNamesEqual(name, binding)) {
        return &canvas;
      }
    }
    return nullptr;
  }

  inline void
  ensureCanvas(DesktopWidgetProfile& profile, const DesktopWidgetState& state, const WaylandOutput& output) {
    if (!findCanvas(profile, state.outputName)) {
      profile.canvases.emplace(state.outputName, DesktopWidgetCanvas{output.logicalWidth, output.logicalHeight});
    }
  }

  inline float
  canvasScale(const DesktopWidgetProfile& profile, const DesktopWidgetState& state, const WaylandOutput& output) {
    const auto* canvas = findCanvas(profile, state.outputName);
    if (!canvas) {
      return 1.0F;
    }
    return std::min(
        outputLogicalWidth(output) / static_cast<float>(canvas->width),
        outputLogicalHeight(output) / static_cast<float>(canvas->height)
    );
  }

  inline bool isPortBinding(std::string_view selector, const WaylandOutput& output) {
    return !selector.empty() && detail::outputNamesEqual(selector, output.connectorName);
  }

  struct OutputSelection {
    const WaylandOutput* output = nullptr;
    bool ambiguous = false;
  };

  inline OutputSelection selectOutput(std::span<const WaylandOutput> outputs, std::string_view selector) {
    const WaylandOutput* selected = nullptr;
    for (const auto& output : outputs) {
      if (!isPortBinding(selector, output) && !detail::matchesDescriptor(selector, output)) {
        continue;
      }
      if (selected != nullptr) {
        return {nullptr, true};
      }
      selected = &output;
    }
    return {selected != nullptr && usableOutput(*selected) ? selected : nullptr, false};
  }

  inline const WaylandOutput* resolveStateOutput(const WaylandConnection& wayland, const DesktopWidgetState& state) {
    return selectOutput(wayland.outputs(), state.outputName).output;
  }

  // Only an explicit assignment can create a port binding. Never downgrade an existing descriptor on hotplug.
  inline std::string outputBinding(std::span<const WaylandOutput> outputs, const WaylandOutput& output) {
    if (detail::hasIdentity(output)) {
      auto descriptor = std::format(
          "{} {} {}", detail::orUnknown(output.make), detail::orUnknown(output.model),
          detail::orUnknown(output.serialNumber)
      );
      if (!selectOutput(outputs, descriptor).ambiguous) {
        return descriptor;
      }
    }
    return output.connectorName;
  }

  namespace detail {
    enum class Pivot { Start, Center, End };

    inline Pivot horizontal(DesktopWidgetAnchor anchor) { return static_cast<Pivot>(std::to_underlying(anchor) % 3); }
    inline Pivot vertical(DesktopWidgetAnchor anchor) { return static_cast<Pivot>(std::to_underlying(anchor) / 3); }

    inline float resolveAxis(float span, float half, Pivot pivot, float offset) {
      if (half > span * 0.5F) {
        return span * 0.5F;
      }
      // Only a negative inset can cross its own edge, and at most as far as the widget center.
      if (pivot == Pivot::Start) {
        return std::clamp(half + offset, 0.0F, span - half);
      }
      if (pivot == Pivot::End) {
        return std::clamp(span - half - offset, half, span);
      }
      return std::clamp(span * 0.5F + offset, half, span - half);
    }

    inline Pivot
    placeAxis(float span, float half, float center, Pivot pivot, float& offset, bool chooseAnchor, float scale) {
      const float middle = span * 0.5F;
      if (half > middle) {
        if (chooseAnchor) {
          offset = 0.0F;
          return Pivot::Center;
        }
        return pivot;
      }
      // A resize or rotation cannot turn an ordinary inset into an intentional overhang.
      const bool allowStart = chooseAnchor || (pivot == Pivot::Start && offset < 0.0F);
      const bool allowEnd = chooseAnchor || (pivot == Pivot::End && offset < 0.0F);
      center = std::clamp(center, allowStart ? 0.0F : half, allowEnd ? span : span - half);
      const float start = center - half;
      const float end = span - half - center;
      const float delta = center - middle;
      if (chooseAnchor) {
        pivot = Pivot::Center;
        if (std::min(start, end) < std::abs(delta)) {
          pivot = start < end ? Pivot::Start : Pivot::End;
        }
      }
      offset = (pivot == Pivot::Start ? start : pivot == Pivot::End ? end : delta) / scale;
      return pivot;
    }

    inline WidgetTransformClampResult resolveBounds(
        const DesktopWidgetState& state, const WaylandOutput& output, const WidgetTransformBounds& bounds, float scale
    ) {
      return {
          resolveAxis(
              outputLogicalWidth(output), bounds.aabbWidth * 0.5F, horizontal(state.anchor), state.offsetX * scale
          ),
          resolveAxis(
              outputLogicalHeight(output), bounds.aabbHeight * 0.5F, vertical(state.anchor), state.offsetY * scale
          ),
      };
    }
  } // namespace detail

  // Geometry and pointer coordinates are in display units. Only saved offsets need conversion here.
  inline WidgetTransformClampResult resolvePlacement(
      const DesktopWidgetState& state, const WaylandOutput& output, float width, float height, float scale = 1.0F
  ) {
    return detail::resolveBounds(
        state, output, computeWidgetTransformBounds(0, 0, width, height, 1, state.rotationRad), scale
    );
  }

  inline WidgetTransformClippedGeometry resolveSurfaceGeometry(
      const DesktopWidgetState& state, const WaylandOutput& output, float width, float height, float scale = 1.0F
  ) {
    const auto bounds = computeWidgetTransformBounds(0, 0, width, height, 1, state.rotationRad);
    return computeClippedWidgetSurfaceGeometry(
        detail::resolveBounds(state, output, bounds, scale), bounds, outputLogicalWidth(output),
        outputLogicalHeight(output)
    );
  }

  inline void placeWidget(
      DesktopWidgetState& state, const WaylandOutput& output, float width, float height, float cx, float cy,
      bool chooseAnchor = true, bool moveX = true, bool moveY = true, float scale = 1.0F
  ) {
    const auto bounds = computeWidgetTransformBounds(0, 0, width, height, 1, state.rotationRad);
    auto x = detail::horizontal(state.anchor);
    auto y = detail::vertical(state.anchor);
    if (moveX) {
      x = detail::placeAxis(
          outputLogicalWidth(output), bounds.aabbWidth * 0.5F, cx, x, state.offsetX, chooseAnchor, scale
      );
    }
    if (moveY) {
      y = detail::placeAxis(
          outputLogicalHeight(output), bounds.aabbHeight * 0.5F, cy, y, state.offsetY, chooseAnchor, scale
      );
    }
    state.anchor = static_cast<DesktopWidgetAnchor>(std::to_underlying(y) * 3 + std::to_underlying(x));
  }

} // namespace desktop_widgets
