#include "picker/theme.h"

#include "ui/style.h"

#include <cerrno>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using nlohmann::json;

namespace xdpu::picker {
  namespace {
    std::optional<Color> themeColor(const json& colors, const char* key) {
      const auto value = colors.find(key);
      if (value == colors.end() || !value->is_string()) {
        return std::nullopt;
      }
      try {
        return hex(value->get_ref<const std::string&>());
      } catch (const std::invalid_argument&) {
        return std::nullopt;
      }
    }
  } // namespace

  std::optional<UmbrielTheme> parseThemeEvent(const json& data) {
    const auto cornerRadius = data.find("corner_radius");
    if (cornerRadius == data.end() || !cornerRadius->is_number_integer()) {
      return std::nullopt;
    }
    const auto radius = cornerRadius->get<long long>();
    if (radius < 0 || radius > 500) {
      return std::nullopt;
    }

    const auto background = themeColor(data, "background");
    const auto textPrimary = themeColor(data, "text_primary");
    const auto textMuted = themeColor(data, "text_muted");
    const auto accentPrimary = themeColor(data, "accent_primary");
    const auto accentSecondary = themeColor(data, "accent_secondary");
    const auto warning = themeColor(data, "warning");
    const auto error = themeColor(data, "error");
    if (!background || !textPrimary || !textMuted || !accentPrimary || !accentSecondary || !warning || !error) {
      return std::nullopt;
    }
    return UmbrielTheme{
        .background = *background,
        .textPrimary = *textPrimary,
        .textMuted = *textMuted,
        .accentPrimary = *accentPrimary,
        .accentSecondary = *accentSecondary,
        .warning = *warning,
        .error = *error,
        .cornerRadius = static_cast<int>(radius),
    };
  }

  Palette paletteFromTheme(const UmbrielTheme& theme) {
    const Color& bg = theme.background;
    const auto container = [&bg](const Color& accent) { return lerpColor(bg, accent, 0.20F); };
    const auto raised = [&](float amount) { return lerpColor(bg, theme.textPrimary, amount); };
    return {
        .primary = theme.accentPrimary,
        .onPrimary = bg,
        .primaryContainer = container(theme.accentPrimary),
        .onPrimaryContainer = theme.textPrimary,
        .secondary = theme.accentSecondary,
        .onSecondary = bg,
        .secondaryContainer = container(theme.accentSecondary),
        .onSecondaryContainer = theme.textPrimary,
        .tertiary = theme.warning,
        .onTertiary = bg,
        .tertiaryContainer = container(theme.warning),
        .onTertiaryContainer = theme.textPrimary,
        .error = theme.error,
        .onError = bg,
        .errorContainer = container(theme.error),
        .onErrorContainer = theme.textPrimary,
        .surface = bg,
        .onSurface = theme.textPrimary,
        .onSurfaceVariant = theme.textMuted,
        .surfaceContainerLow = raised(0.04F),
        .surfaceContainer = raised(0.07F),
        .surfaceContainerHigh = raised(0.10F),
        .surfaceContainerHighest = raised(0.13F),
        .outlineVariant = raised(0.18F),
        .shadow = hex("#000000"),
        .scrim = hex("#000000"),
    };
  }

  float radiusScale(int cornerRadius) { return static_cast<float>(cornerRadius) / Style::radiusXl; }

  bool applyThemeGlobals(const std::optional<UmbrielTheme>& theme) {
    setPalette(theme ? paletteFromTheme(*theme) : ui::defaultDarkPalette());
    if (!theme) {
      return false;
    }
    const float previous = Style::cornerRadiusScale();
    Style::setCornerRadiusScale(radiusScale(theme->cornerRadius));
    return Style::cornerRadiusScale() != previous;
  }

  ThemeSubscription::ThemeSubscription()
      : m_events({"theme"}, [this](std::string_view event, json&& data) {
          if (event == "theme") {
            if (auto theme = parseThemeEvent(data); theme && theme != m_last) {
              m_last = std::move(theme);
              if (m_handler) {
                m_handler(*m_last);
              }
            }
          }
          return true;
        }) {}

  std::optional<UmbrielTheme> ThemeSubscription::waitForInitial(std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (m_events.fd() >= 0 && !m_last) {
      const auto remaining =
          std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
      if (remaining <= 0) {
        break;
      }
      pollfd fd{.fd = m_events.fd(), .events = POLLIN, .revents = 0};
      const int ready = ::poll(&fd, 1, static_cast<int>(remaining));
      if (ready < 0 && errno == EINTR) {
        continue;
      }
      if (ready <= 0) {
        break;
      }
      m_events.dispatch(fd.revents);
    }
    return m_last;
  }

  void ThemeSubscription::setHandler(Handler handler) { m_handler = std::move(handler); }
} // namespace xdpu::picker
