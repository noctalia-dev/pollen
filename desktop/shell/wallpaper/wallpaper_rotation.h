#pragma once

#include "shell/wallpaper/wallpaper_shuffle_state.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;
struct WaylandOutput;

namespace pollen::desktop::theme {
  class ThemeService;
}

struct WallpaperChange {
  std::string path;
  std::string connector;
};

// Switches outputs to another image from the configured directories, on request and on the automation interval.
// It only persists the new paths; the wallpaper change callback of ConfigService makes them visible.
class WallpaperRotation {
public:
  enum class Pick : std::uint8_t {
    Random,
    Previous,
    Next,
  };

  enum class [[nodiscard]] Outcome : std::uint8_t {
    Changed,     // at least one output was switched to a new wallpaper
    NoChange,    // wallpapers were found but there was nothing new to switch to
    Unavailable, // wallpaper disabled, target unknown, or no candidate images
  };

  using Outputs = std::vector<const WaylandOutput*>;

  // shownOutputs returns the outputs that have a wallpaper surface now.
  WallpaperRotation(
      ConfigService& config, const pollen::desktop::theme::ThemeService& themeService,
      std::function<Outputs()> shownOutputs
  );

  // Automation pauses while the gate returns false.
  void setAutomationGate(std::function<bool()> gate);
  // Rotates before any surface exists. Hold a ConfigService::WallpaperBatch around it to act on the returned
  // changes before the wallpaper change callback runs.
  [[nodiscard]] std::vector<WallpaperChange> runStartupAutomation(const Outputs& outputs);
  void onSecondTick();
  // When automation next needs a tick to rotate, or nullopt while it cannot run.
  // Lets the time source wake for the rotation interval instead of polling.
  [[nodiscard]] std::optional<std::chrono::system_clock::time_point> nextAutomationDeadline() const;
  // Puts the next automatic switch a full interval away.
  void restartInterval();
  // Makes automation rotate on the next tick.
  void reset();

  // Switches one output, or all shown ones.
  Outcome switchTo(Pick pick, std::optional<std::string_view> connector = std::nullopt);

private:
  struct EachResult {
    bool hasCandidates = false;
    std::vector<WallpaperChange> changes;
  };

  [[nodiscard]] bool automationAllowed() const;
  std::vector<WallpaperChange> rotate(const Outputs& outputs, std::string_view source);
  // Gives every output its own pick.
  EachResult switchEach(std::span<const WaylandOutput* const> outputs, Pick pick, std::string_view source);
  // Gives the outputs and the default the same path.
  std::vector<WallpaperChange> switchAll(const Outputs& outputs, const std::string& path, std::string_view source);
  // The image that follows the current one of an output, or of the default without an output. nullopt when its
  // directory has no images.
  std::optional<std::string> pickPath(const WaylandOutput* output, Pick pick);

  ConfigService& m_config;
  const pollen::desktop::theme::ThemeService& m_themeService;
  std::function<Outputs()> m_shownOutputs;
  std::function<bool()> m_automationGate;
  wallpaper::ShuffleState m_shuffleState;
  std::int64_t m_lastSecondStamp = -1;
  std::int64_t m_lastSwitchSecond = -1;
};
