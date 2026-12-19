#include "config/types/brightness.h"
#include "config/types/location.h"
#include "system/brightness/brightness_scheduler.h"
#include "test_check.h"

#include <chrono>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace {

  std::chrono::system_clock::time_point localTime(int hour, int minute) {
    std::tm tm{};
    tm.tm_year = 126; // 2026
    tm.tm_mon = 5;
    tm.tm_mday = 15;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_isdst = -1;
    return std::chrono::system_clock::from_time_t(std::mktime(&tm));
  }

  LocationConfig manualLocation() {
    LocationConfig loc;
    loc.autoLocate = false;
    loc.customSchedule = true;
    loc.sunset = "20:00";
    loc.sunrise = "06:00";
    return loc;
  }

  BrightnessConfig baseConfig() {
    BrightnessConfig cfg;
    cfg.enableScheduledBrightness = true;
    cfg.minimumBrightness = 0.05F;
    cfg.scheduledDayBrightness = 0.80F;
    cfg.scheduledNightBrightness = 0.20F;
    return cfg;
  }

  brightness::ScheduledDisplay displayWith(float brightness) {
    return brightness::ScheduledDisplay{
        .id = "eDP-1",
        .connectorName = "eDP-1",
        .brightness = brightness,
        .maxRaw = 100,
        .controllable = true,
    };
  }

  void testFadeAndReanchor() {
    auto now = localTime(19, 45); // 15m before 20:00 sunset (progress = 0.5 in 30m halfFade)
    BrightnessScheduleTiming timing{
        .minTickInterval = std::chrono::seconds{2},
        .maxTickInterval = std::chrono::seconds{60},
        .halfFade = std::chrono::minutes{30},
    };
    brightness::BrightnessScheduler scheduler(timing, [&] { return now; });
    const LocationConfig loc = manualLocation();
    const BrightnessConfig cfg = baseConfig();

    std::vector<std::pair<std::string, float>> writes;
    auto record = [&](const std::string& id, float value) { writes.emplace_back(id, value); };

    // Anchor captures current brightness (0.80) at progress 0.5; target is night (0.20).
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.80F)}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.50F, 0.02F);

    // Reanchor mid-fade at 0.90; at the same timestamp the ramp restarts from 0.90.
    writes.clear();
    scheduler.reanchor("eDP-1", 0.90F, loc, std::nullopt, std::nullopt);
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.90F)}, record);
    TEST_CHECK(writes.empty());

    // Halfway through the remaining 15 minutes (19:52:30 -> progress = 0.75): lerp(0.90, 0.20, 0.5) = 0.55.
    now = localTime(19, 52) + std::chrono::seconds{30};
    writes.clear();
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.90F)}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.55F, 0.02F);
  }

  void testBaselineRestoreAfterSunrise() {
    auto now = localTime(19, 35); // 25m before 20:00 sunset (eval.night == false) -> captures daytime baseline
    BrightnessScheduleTiming timing{
        .minTickInterval = std::chrono::seconds{2},
        .maxTickInterval = std::chrono::seconds{60},
        .halfFade = std::chrono::minutes{30},
    };
    brightness::BrightnessScheduler scheduler(timing, [&] { return now; });
    const LocationConfig loc = manualLocation();
    const BrightnessConfig cfg = baseConfig();

    std::vector<std::pair<std::string, float>> writes;
    auto record = [&](const std::string& id, float value) { writes.emplace_back(id, value); };

    // Capture pre-sunset daytime brightness (0.95 > day target 0.80) as baseline.
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.95F)}, record);

    // After sunrise (steady-state day): restores baseline 0.95, not global 0.80.
    now = localTime(8, 0);
    writes.clear();
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.20F)}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.95F, 0.02F);

    // Repeating at steady-state day is suppressed (dedup).
    writes.clear();
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {displayWith(0.95F)}, record);
    TEST_CHECK(writes.empty());
  }

  void testPerDisplayOverrides() {
    auto now = localTime(12, 0);
    BrightnessScheduleTiming timing{};
    brightness::BrightnessScheduler scheduler(timing, [&] { return now; });
    const LocationConfig loc = manualLocation();
    BrightnessConfig cfg = baseConfig();

    auto d = displayWith(0.50F);
    d.dayOverride = 0.65F;
    d.nightOverride = 0.15F;

    std::vector<std::pair<std::string, float>> writes;
    auto record = [&](const std::string& id, float value) { writes.emplace_back(id, value); };

    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {d}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.65F, 0.01F);

    now = localTime(22, 0);
    writes.clear();
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {d}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.15F, 0.01F);

    // syncBrightnessOfAllMonitors ignores per-display overrides.
    cfg.syncBrightnessOfAllMonitors = true;
    scheduler.clearLastScheduled();
    writes.clear();
    scheduler.apply(cfg, loc, std::nullopt, std::nullopt, {d}, record);
    TEST_CHECK(writes.size() == 1);
    TEST_NEAR(writes[0].second, 0.20F, 0.01F);
  }

  void testIndependentMonitorOverrideMerge() {
    BrightnessMonitorOverride nightOnly;
    nightOnly.match = "A";
    nightOnly.scheduledNightBrightness = 0.12F;

    BrightnessMonitorOverride dayOnly;
    dayOnly.match = "B";
    dayOnly.scheduledDayBrightness = 0.72F;

    BrightnessMonitorOverride lowerPriorityBoth;
    lowerPriorityBoth.match = "C";
    lowerPriorityBoth.scheduledDayBrightness = 0.99F;
    lowerPriorityBoth.scheduledNightBrightness = 0.99F;

    const auto resolved =
        brightness::resolveScheduledOverrides({nightOnly, dayOnly, lowerPriorityBoth}, [](const std::string& match) {
          return match == "A" || match == "B" || match == "C";
        });
    TEST_CHECK(resolved.night.has_value());
    TEST_CHECK(resolved.day.has_value());
    TEST_NEAR(*resolved.night, 0.12F, 0.001F);
    TEST_NEAR(*resolved.day, 0.72F, 0.001F);
  }

} // namespace

int main() {
  testFadeAndReanchor();
  testBaselineRestoreAfterSunrise();
  testPerDisplayOverrides();
  testIndependentMonitorOverrideMerge();
  return 0;
}
