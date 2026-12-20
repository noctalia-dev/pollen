#pragma once

#include "capture/screenshot_delivery.h"
#include "capture/screenshot_image.h"
#include "capture/screenshot_region_overlay.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ConfigService;
class RenderContext;
class WaylandConnection;
struct wl_output;

namespace capture {

  // Interactive region or output selection: configures the region overlay from settings, remembers the
  // last region, applies the Copy/Save confirm actions to the capture options, and hands the choice back.
  class RegionSelection {
  public:
    struct Hooks {
      std::function<void(const std::string& message)> failed;
      std::function<void()> cancelled;
      // `frozen` carries the overlay's frozen frames when the capture uses them.
      std::function<void(
          wl_output* output, const ScreenshotOutputOptions& options, std::optional<std::vector<FrozenScreenshot>> frozen
      )>
          outputPicked;
      std::function<void(
          LogicalRect region, const ScreenshotOutputOptions& options,
          std::optional<std::vector<FrozenScreenshot>> frozen
      )>
          regionPicked;
    };

    RegionSelection(WaylandConnection& wayland, ConfigService& configService, Hooks hooks);
    ~RegionSelection();

    RegionSelection(const RegionSelection&) = delete;
    RegionSelection& operator=(const RegionSelection&) = delete;

    // Starts selecting a region (or an output when `fullscreenPick`); over `frozen` frames when given.
    void begin(
        RenderContext& renderContext, const ScreenshotOutputOptions& options, bool fullscreenPick,
        std::vector<FrozenScreenshot> frozen
    );
    void cancel();
    // nullptr until the first selection.
    [[nodiscard]] ScreenshotRegionOverlay* overlay() const noexcept { return m_overlay.get(); }

  private:
    void ensure(RenderContext& renderContext);
    void onComplete(std::optional<LogicalRect> region, wl_output* output, ConfirmAction action);
    [[nodiscard]] std::optional<std::vector<FrozenScreenshot>> takeFrozen(const ScreenshotOutputOptions& options);

    WaylandConnection& m_wayland;
    ConfigService& m_configService;
    Hooks m_hooks;
    std::unique_ptr<ScreenshotRegionOverlay> m_overlay;
    ScreenshotOutputOptions m_options;
    bool m_fullscreenPick = false;
  };

} // namespace capture
