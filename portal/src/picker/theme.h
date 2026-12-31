#pragma once

#include "render/core/color.h"
#include "ui/palette.h"
#include "umbriel-ipc/event_poll_source.h"

#include <chrono>
#include <functional>
#include <optional>

namespace xdpu::picker {

  // Umbriel's `theme` IPC event: the compositor's [colors] and appearance.corner_radius.
  struct UmbrielTheme {
    Color background;
    Color textPrimary;
    Color textMuted;
    Color accentPrimary;
    Color accentSecondary;
    Color warning;
    Color error;
    int cornerRadius = 0;

    bool operator==(const UmbrielTheme&) const = default;
  };

  // The decoded data object from a theme event.
  std::optional<UmbrielTheme> parseThemeEvent(const nlohmann::json& data);
  Palette paletteFromTheme(const UmbrielTheme& theme);
  // Corner radius in pixels to the library's radius scale, where 1.0 is Style::radiusXl.
  float radiusScale(int cornerRadius);
  // Sets the palette, and the radius scale when a theme is given. True when the radius scale changed, which
  // needs a scene rebuild: controls read radii only when they are built.
  bool applyThemeGlobals(const std::optional<UmbrielTheme>& theme);

  class ThemeSubscription {
  public:
    using Handler = std::function<void(const UmbrielTheme&)>;

    ThemeSubscription();

    // Blocks until Umbriel's reply to the subscription carries the current theme, or the timeout passes.
    std::optional<UmbrielTheme> waitForInitial(std::chrono::milliseconds timeout);
    // Called for each later theme that differs from the last one seen.
    void setHandler(Handler handler);

    PollSource& pollSource() { return m_pollSource; }

  private:
    std::optional<UmbrielTheme> m_last;
    Handler m_handler;
    pollen::umbriel::ipc::EventConnection m_events;
    pollen::umbriel::ipc::EventPollSource m_pollSource{m_events};
  };

} // namespace xdpu::picker
