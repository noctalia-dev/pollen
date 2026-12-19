#pragma once

#include "core/timer_manager.h"
#include "system/brightness/brightness_service.h"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct BrightnessConfig;
struct BrightnessMonitorOverride;
struct LocationConfig;

namespace brightness {

  struct ScheduledOverrides {
    std::optional<float> day;
    std::optional<float> night;
  };

  // Resolves the first matching day and night override independently across monitor overrides.
  ScheduledOverrides resolveScheduledOverrides(
      const std::vector<BrightnessMonitorOverride>& overrides,
      const std::function<bool(const std::string& match)>& matches
  );

  struct ScheduledDisplay {
    std::string id;
    std::string connectorName;
    float brightness = 0.0F;
    int maxRaw = 0;
    bool controllable = false;
    std::optional<float> dayOverride;
    std::optional<float> nightOverride;
  };

  // Owns the day/night brightness schedule timer, fade-window anchors, baseline levels,
  // and per-display suppression state.
  class BrightnessScheduler {
  public:
    BrightnessScheduler(BrightnessScheduleTiming timing, BrightnessClockFn clockFn);

    bool scheduledWriteActive() const noexcept { return m_scheduledWriteActive; }
    void clearLastScheduled() { m_lastScheduledBrightness.clear(); }
    void clearLastScheduled(const std::string& displayId) { m_lastScheduledBrightness.erase(displayId); }
    void reset();

    void reanchor(
        const std::string& displayId, float brightness, const LocationConfig& location, std::optional<double> latitude,
        std::optional<double> longitude
    );

    void apply(
        const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
        std::optional<double> longitude, const std::vector<ScheduledDisplay>& displays,
        const std::function<void(const std::string& id, float value)>& applyFn
    );

    void
    run(const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
        std::optional<double> longitude, const std::vector<ScheduledDisplay>& displays,
        const std::function<void(const std::string& id, float value)>& applyFn, const std::function<void()>& onTick);

  private:
    struct FadeStart {
      float level = 1.0F;
      float progress = 0.0F; // window progress (0..1) at which level was captured
    };
    void scheduleTimer(
        const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
        std::optional<double> longitude, const std::function<void()>& onTick
    );

    BrightnessScheduleTiming m_timing;
    BrightnessClockFn m_clock;
    Timer m_timer;
    bool m_fadeSnapshotCaptured = false;
    bool m_fadePhaseAtEntry = false;
    std::unordered_map<std::string, float> m_baselineBrightness;
    std::unordered_map<std::string, FadeStart> m_fadeStarts;
    std::unordered_map<std::string, float> m_lastScheduledBrightness;
    std::optional<std::chrono::milliseconds> m_fadeStepDelay;
    bool m_scheduledWriteActive = false;
  };

} // namespace brightness
