#include "system/brightness/brightness_scheduler.h"

#include "config/types/brightness.h"
#include "config/types/location.h"
#include "core/log.h"
#include "system/day_night_schedule.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace brightness {

  namespace {

    constexpr Logger kLog("brightness");

    float scheduleStep(const ScheduledDisplay& display) {
      return display.maxRaw > 0 ? std::max(0.01F, 1.0F / static_cast<float>(display.maxRaw)) : 0.01F;
    }

    bool sameRawLevel(const ScheduledDisplay& display, float a, float b) {
      if (display.maxRaw <= 0) {
        return std::abs(a - b) < 1e-4F;
      }
      const auto maxRaw = static_cast<float>(display.maxRaw);
      return std::llround(a * maxRaw) == std::llround(b * maxRaw);
    }

  } // namespace

  ScheduledOverrides resolveScheduledOverrides(
      const std::vector<BrightnessMonitorOverride>& overrides,
      const std::function<bool(const std::string& match)>& matches
  ) {
    ScheduledOverrides out;
    for (const auto& monitorOverride : overrides) {
      if (monitorOverride.match.empty() || !matches(monitorOverride.match)) {
        continue;
      }
      if (!out.day.has_value() && monitorOverride.scheduledDayBrightness.has_value()) {
        out.day = monitorOverride.scheduledDayBrightness;
      }
      if (!out.night.has_value() && monitorOverride.scheduledNightBrightness.has_value()) {
        out.night = monitorOverride.scheduledNightBrightness;
      }
      if (out.day.has_value() && out.night.has_value()) {
        break;
      }
    }
    return out;
  }

  BrightnessScheduler::BrightnessScheduler(BrightnessScheduleTiming timing, BrightnessClockFn clockFn)
      : m_timing(timing), m_clock(clockFn ? std::move(clockFn) : [] { return std::chrono::system_clock::now(); }) {}

  void BrightnessScheduler::reset() {
    m_fadeSnapshotCaptured = false;
    m_fadePhaseAtEntry = false;
    m_baselineBrightness.clear();
    m_fadeStarts.clear();
    m_lastScheduledBrightness.clear();
    m_fadeStepDelay.reset();
  }

  void BrightnessScheduler::reanchor(
      const std::string& displayId, float brightness, const LocationConfig& location, std::optional<double> latitude,
      std::optional<double> longitude
  ) {
    auto it = m_fadeStarts.find(displayId);
    if (it == m_fadeStarts.end()) {
      return;
    }
    const auto eval = day_night_schedule::evaluate(location, latitude, longitude, m_clock());
    if (eval.untilBoundary >= m_timing.halfFade) {
      return;
    }
    const auto halfFade = static_cast<float>(m_timing.halfFade.count());
    const float progress = 1.0F - (static_cast<float>(eval.untilBoundary.count()) / halfFade);
    it->second = FadeStart{brightness, progress};
  }

  void BrightnessScheduler::run(
      const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
      std::optional<double> longitude, const std::vector<ScheduledDisplay>& displays,
      const std::function<void(const std::string& id, float value)>& applyFn, const std::function<void()>& onTick
  ) {
    apply(config, location, latitude, longitude, displays, applyFn);
    scheduleTimer(config, location, latitude, longitude, onTick);
  }

  void BrightnessScheduler::scheduleTimer(
      const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
      std::optional<double> longitude, const std::function<void()>& onTick
  ) {
    if (!config.enableScheduledBrightness) {
      m_timer.stop();
      return;
    }

    const bool manualMode = day_night_schedule::isManualMode(location);
    const auto eval = day_night_schedule::evaluate(location, latitude, longitude, m_clock());

    if (!manualMode) {
      const auto coords = day_night_schedule::resolveCoordinates(location, latitude, longitude);
      if (!coords.latitude.has_value() || !coords.longitude.has_value()) {
        m_timer.stop();
        return;
      }
    }

    std::chrono::milliseconds delay = eval.untilBoundary - m_timing.halfFade;
    if (eval.untilBoundary < m_timing.halfFade) {
      delay = std::clamp(
          m_fadeStepDelay.value_or(m_timing.maxTickInterval), m_timing.minTickInterval, m_timing.maxTickInterval
      );
    }
    delay = std::min(delay, eval.untilBoundary);
    const bool firesAtBoundary = delay == eval.untilBoundary;
    m_timer.start(delay, [onTick, firesAtBoundary] {
      if (firesAtBoundary) {
        kLog.info("brightness schedule: phase boundary reached");
      }
      onTick();
    });
  }

  void BrightnessScheduler::apply(
      const BrightnessConfig& config, const LocationConfig& location, std::optional<double> latitude,
      std::optional<double> longitude, const std::vector<ScheduledDisplay>& displays,
      const std::function<void(const std::string& id, float value)>& applyFn
  ) {
    if (!config.enableScheduledBrightness) {
      reset();
      return;
    }

    const auto eval = day_night_schedule::evaluate(location, latitude, longitude, m_clock());

    if (!day_night_schedule::isManualMode(location)) {
      const auto coords = day_night_schedule::resolveCoordinates(location, latitude, longitude);
      if (!coords.latitude.has_value() || !coords.longitude.has_value()) {
        reset();
        return;
      }
    }

    const float dayBright = config.scheduledDayBrightness;
    const float nightBright = config.scheduledNightBrightness;

    auto scheduledTargetFor = [&](const ScheduledDisplay& display, bool day) -> float {
      if (config.syncBrightnessOfAllMonitors) {
        return day ? dayBright : nightBright;
      }
      const std::optional<float>& value = day ? display.dayOverride : display.nightOverride;
      return value.value_or(day ? dayBright : nightBright);
    };

    const auto halfFade = static_cast<float>(m_timing.halfFade.count());
    const auto untilMs = static_cast<float>(eval.untilBoundary.count());

    const bool transitioning = untilMs < halfFade;
    const float progress = transitioning ? 1.0F - (untilMs / halfFade) : 0.0F;

    if (transitioning) {
      const bool phaseFlipped = m_fadeSnapshotCaptured && m_fadePhaseAtEntry != eval.night;
      if (!m_fadeSnapshotCaptured || phaseFlipped) {
        m_fadeSnapshotCaptured = true;
        m_fadePhaseAtEntry = eval.night;
        for (const auto& display : displays) {
          if (display.controllable) {
            const float level = std::clamp(display.brightness, config.minimumBrightness, 1.0F);
            m_fadeStarts[display.id] = FadeStart{level, phaseFlipped ? progress : 0.0F};
            if (!eval.night) {
              m_baselineBrightness[display.id] = level;
            }
          }
        }
      }
    } else {
      m_fadeSnapshotCaptured = false;
      m_fadePhaseAtEntry = false;
      m_fadeStarts.clear();
    }

    m_fadeStepDelay.reset();
    m_scheduledWriteActive = true;
    for (const auto& display : displays) {
      if (!display.controllable) {
        continue;
      }

      const bool destDay = transitioning ? eval.night : !eval.night;
      float target = scheduledTargetFor(display, destDay);
      if (destDay) {
        auto it = m_baselineBrightness.find(display.id);
        if (it != m_baselineBrightness.end()) {
          target = std::max(target, it->second);
        }
      }
      target = std::clamp(target, config.minimumBrightness, 1.0F);

      if (!transitioning) {
        const auto applied = m_lastScheduledBrightness.find(display.id);
        if (applied != m_lastScheduledBrightness.end() && applied->second == target) {
          continue;
        }
        m_lastScheduledBrightness[display.id] = target;
        applyFn(display.id, target);
        continue;
      }

      auto startIt = m_fadeStarts.find(display.id);
      if (startIt == m_fadeStarts.end()) {
        const float level = std::clamp(display.brightness, config.minimumBrightness, 1.0F);
        startIt = m_fadeStarts.emplace(display.id, FadeStart{level, progress}).first;
      }
      const float anchor = startIt->second.progress;
      const float span = std::max(1.0F - anchor, 1e-6F);
      const float value = std::clamp(
          std::lerp(startIt->second.level, target, std::clamp((progress - anchor) / span, 0.0F, 1.0F)),
          config.minimumBrightness, 1.0F
      );

      const float remaining = std::abs(target - value);
      const float step = scheduleStep(display);
      if (remaining >= step * 0.5F && untilMs > 0.0F) {
        const auto stepDelay = std::chrono::milliseconds(static_cast<std::int64_t>(untilMs * step / remaining));
        m_fadeStepDelay = m_fadeStepDelay.has_value() ? std::min(*m_fadeStepDelay, stepDelay) : stepDelay;
      }

      m_lastScheduledBrightness[display.id] = value;
      if (sameRawLevel(display, display.brightness, value)) {
        continue;
      }
      applyFn(display.id, value);
    }
    m_scheduledWriteActive = false;
  }

} // namespace brightness
