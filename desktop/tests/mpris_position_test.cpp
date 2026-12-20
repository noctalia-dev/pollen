#include "dbus/mpris/mpris_position.h"
#include "dbus/mpris/mpris_snapshot.h"
#include "test_check.h"

#include <chrono>
#include <cmath>

namespace {

  using namespace std::chrono_literals;
  using mpris::SampleAction;
  using mpris::SampleRetry;

  MprisPlayerInfo playing(std::int64_t lengthUs = 200'000'000) {
    MprisPlayerInfo player;
    player.busName = "org.mpris.MediaPlayer2.test";
    player.playbackStatus = "Playing";
    player.lengthUs = lengthUs;
    return player;
  }

  void testSteadyPlaybackAcceptsAndProjects() {
    auto player = playing();
    mpris::PlayerTracking tracking;
    const auto t0 = std::chrono::steady_clock::now();

    const auto result = mpris::evaluatePositionSample(player, tracking, 5'000'000, t0);
    TEST_CHECK(result.action == SampleAction::Accept);
    TEST_CHECK(result.positionUs == 5'000'000);
    TEST_CHECK(tracking.hasAuthoritativePositionSample);

    player.positionUs = result.positionUs;
    TEST_CHECK(mpris::projectPositionUs(player, tracking, t0 + 2s) == 7'000'000);
    player.rate = 2.0;
    TEST_CHECK(mpris::projectPositionUs(player, tracking, t0 + 2s) == 9'000'000);
    // Clamped to the track length.
    TEST_CHECK(mpris::projectPositionUs(player, tracking, t0 + 1000s) == player.lengthUs);
    player.playbackStatus = "Stopped";
    TEST_CHECK(mpris::projectPositionUs(player, tracking, t0 + 2s) == 0);
  }

  void testImplausibleSampleAfterTrackChangeNeedsConfirmation() {
    auto player = playing();
    player.playbackStatus = "Paused";
    mpris::PlayerTracking tracking;
    const auto t0 = std::chrono::steady_clock::now();
    tracking.lastLogicalTrackChangeAt = t0 - 1s;

    // 90s, one second after a track change, cannot belong to the new track yet: hold it as a candidate.
    const auto first = mpris::evaluatePositionSample(player, tracking, 90'000'000, t0);
    TEST_CHECK(first.action == SampleAction::Ignore);
    TEST_CHECK(tracking.pendingPositionCandidateUs == 90'000'000);

    // The same position reported again within the match window confirms it.
    const auto second = mpris::evaluatePositionSample(player, tracking, 90'000'000, t0 + 500ms);
    TEST_CHECK(second.action == SampleAction::Accept);
    TEST_CHECK(second.positionUs == 90'000'000);
    TEST_CHECK(!tracking.pendingPositionCandidateUs.has_value());
  }

  void testPreviousTrackContinuationResetsToZero() {
    auto player = playing();
    player.positionUs = 42'000'000;
    mpris::PlayerTracking tracking;
    const auto t0 = std::chrono::steady_clock::now();
    tracking.lastLogicalTrackChangeAt = t0 - 1s;
    tracking.previousTrackRawPositionUs = 120'000'000;

    // Still the old track's clock: rebase onto it, show 0, and re-read soon.
    const auto result = mpris::evaluatePositionSample(player, tracking, 121'000'000, t0);
    TEST_CHECK(result.action == SampleAction::ResetToZero);
    TEST_CHECK(result.retry == SampleRetry::Position);
    TEST_CHECK(tracking.positionOffsetUs == 121'000'000);

    // Later samples are read relative to that offset.
    tracking.previousTrackRawPositionUs.reset();
    const auto next = mpris::evaluatePositionSample(player, tracking, 122'500'000, t0 + 1500ms);
    TEST_CHECK(next.action == SampleAction::Accept);
    TEST_CHECK(next.positionUs == 1'500'000);
  }

  void testZeroSampleDoesNotRewindWithoutPositionSignal() {
    auto player = playing();
    player.playbackStatus = "Paused";
    player.positionUs = 30'000'000;
    mpris::PlayerTracking tracking;
    tracking.hasAuthoritativePositionSample = true;
    const auto t0 = std::chrono::steady_clock::now();

    // A bare 0 from a polled read is a player glitch, not a rewind.
    TEST_CHECK(mpris::evaluatePositionSample(player, tracking, 0, t0).action == SampleAction::Ignore);
    // After a Position PropertiesChanged, 0 is a real seek to the start.
    tracking.pendingPositionSignalRefresh = true;
    const auto withSignal = mpris::evaluatePositionSample(player, tracking, 0, t0);
    TEST_CHECK(withSignal.action == SampleAction::Accept);
    TEST_CHECK(withSignal.positionUs == 0);
  }

  void testTrackChangeRebasesAndVolumeEchoIsHeld() {
    const auto t0 = std::chrono::steady_clock::now();
    mpris::PlayerTracking tracking;
    MprisPlayerInfo first = playing();
    first.trackId = "/track/1";
    first.title = "One";
    first.positionUs = 80'000'000;
    const auto initial = mpris::initialSnapshot(first, tracking, true, t0);
    TEST_CHECK(initial.positionUs == 80'000'000);
    tracking.hasAuthoritativePositionSample = true;

    // The player names the next track but still reports the old track's clock.
    MprisPlayerInfo second = first;
    second.trackId = "/track/2";
    second.title = "Two";
    second.positionUs = 81'000'000;
    const auto merged = mpris::mergeSnapshot(initial, second, tracking, false, t0 + 1s);
    TEST_CHECK(merged.info.title == "Two");
    TEST_CHECK(merged.info.positionUs == 0);
    TEST_CHECK(tracking.positionOffsetUs == 81'000'000);
    TEST_CHECK(tracking.previousTrackRawPositionUs == 80'000'000);
    TEST_CHECK(!tracking.hasAuthoritativePositionSample);

    // A volume we just wrote survives a stale echo.
    tracking.relativeAdjust = {.lastAt = t0 + 2s, .target = 0.4F, .gesture = 0};
    MprisPlayerInfo echo = merged.info;
    echo.volume = 0.9;
    const auto held = mpris::mergeSnapshot(merged.info, echo, tracking, false, t0 + 2s + 100ms);
    TEST_CHECK(std::abs(held.info.volume - 0.4) < 1e-6);
  }

} // namespace

int main() {
  testTrackChangeRebasesAndVolumeEchoIsHeld();
  testSteadyPlaybackAcceptsAndProjects();
  testImplausibleSampleAfterTrackChangeNeedsConfirmation();
  testPreviousTrackContinuationResetsToZero();
  testZeroSampleDoesNotRewindWithoutPositionSignal();
  return 0;
}
