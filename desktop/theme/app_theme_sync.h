#pragma once

#include "core/timer_manager.h"
#include "theme/gtk_theme.h"
#include "theme/palette.h"
#include "theme/qt_color_scheme.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

class ConfigService;
class HookManager;

namespace pollen::desktop::theme {

  class TemplateApplyService;
  class ThemeService;

  void applyAppStyles(const ConfigService& config, GtkThemeSync& gtk, QtColorScheme& qt);

  // Carries the resolved theme to other programs: applies the templates, writes the GNOME color scheme and fires
  // the theme hooks.
  class AppThemeSync {
  public:
    AppThemeSync(
        ConfigService& config, const ThemeService& theme, const TemplateApplyService& templates,
        const HookManager& hooks, std::function<bool()> wallpaperChangeInProgress
    );

    AppThemeSync(const AppThemeSync&) = delete;
    AppThemeSync& operator=(const AppThemeSync&) = delete;

    void onThemeResolved(const GeneratedPalette& generated, std::string_view mode);
    void onConfigReload();
    const GtkThemeSync& gtkThemes() const { return m_gtk; }
    const QtColorScheme& qtColorScheme() const { return m_qt; }
    // Holds template application while a wallpaper change is decoding or transitioning.
    void onWallpaperChange();

  private:
    const ConfigService& m_config;
    GtkThemeSync m_gtk;
    QtColorScheme m_qt;
    const ThemeService& m_theme;
    const TemplateApplyService& m_templates;
    const HookManager& m_hooks;
    std::function<bool()> m_wallpaperChangeInProgress;
    std::optional<std::string> m_lastMode;
    std::optional<GeneratedPalette> m_lastPalette;
    bool m_lastSyncColorScheme;
    Timer m_templateHoldTimer;
  };

} // namespace pollen::desktop::theme
