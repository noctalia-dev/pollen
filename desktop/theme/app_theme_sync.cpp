#include "theme/app_theme_sync.h"

#include "config/config_service.h"
#include "hooks/hook_manager.h"
#include "system/process/process.h"
#include "theme/qt_widget_style.h"
#include "theme/template_apply_service.h"
#include "theme/theme_service.h"

#include <chrono>
#include <utility>

namespace pollen::desktop::theme {

  namespace {
    constexpr auto kTemplateHoldPoll = std::chrono::milliseconds(100);
    // Bounds the hold so a stream of redirected transitions cannot starve template application.
    constexpr auto kTemplateHoldLimit = std::chrono::seconds(10);

    void syncGSettingsColorScheme(std::string_view mode) {
      if (mode.empty()) {
        return;
      }
      const std::string pref = mode == "light" ? "prefer-light" : "prefer-dark";
      if (process::commandExists("gsettings")) {
        std::string cmd = "gsettings set org.gnome.desktop.interface color-scheme \"";
        cmd += pref;
        cmd += '\"';
        (void)process::runAsync(cmd);
      } else if (process::commandExists("dconf")) {
        std::string cmd = "dconf write /org/gnome/desktop/interface/color-scheme \"'";
        cmd += pref;
        cmd += "'\"";
        (void)process::runAsync(cmd);
      }
    }
  } // namespace

  AppThemeSync::AppThemeSync(
      ConfigService& config, const ThemeService& theme, const TemplateApplyService& templates, const HookManager& hooks,
      std::function<bool()> wallpaperChangeInProgress
  )
      : m_config(config), m_gtk(config), m_qt(config), m_theme(theme), m_templates(templates), m_hooks(hooks),
        m_wallpaperChangeInProgress(std::move(wallpaperChangeInProgress)),
        m_lastSyncColorScheme(config.config().theme.syncColorScheme) {
    // Fire colors_changed only for an applied palette that actually changed.
    m_templates.setAfterApplyCallback([this](std::string_view appliedMode, bool paletteChanged) {
      const auto& scheme = m_config.config().theme.qtColorScheme;
      if (scheme == ipc::qt::generatedId) {
        m_qt.apply(scheme);
      }
      if (m_config.config().theme.syncColorScheme) {
        syncGSettingsColorScheme(appliedMode);
      }
      if (paletteChanged) {
        m_hooks.fire(HookKind::ColorsChanged);
      }
    });
  }

  void applyAppStyles(const ConfigService& config, GtkThemeSync& gtk, QtColorScheme& qt) {
    const auto& theme = config.config().theme;
    gtk.apply();
    applyQtWidgetStyle(theme.qtWidgetStyle);
    qt.apply(theme.qtColorScheme);
  }

  void AppThemeSync::onThemeResolved(const GeneratedPalette& generated, std::string_view mode) {
    if (!m_lastMode) {
      applyAppStyles(m_config, m_gtk, m_qt);
    }
    const std::string resolvedMode(mode);
    const std::string configuredMode(enumToKey(kThemeModes, m_theme.configuredMode()));
    const std::optional<std::string> previousMode = std::exchange(m_lastMode, resolvedMode);
    const bool colorsChanged = !m_lastPalette.has_value() || *m_lastPalette != generated;
    m_lastPalette = generated;
    m_templates.apply(generated, mode, /*force=*/false, /*paletteChanged=*/colorsChanged);
    if (previousMode.has_value() && *previousMode != resolvedMode) {
      m_hooks.fire(
          HookKind::ThemeModeChanged,
          {{"POLLEN_DESKTOP_THEME_MODE", resolvedMode},
           {"POLLEN_DESKTOP_THEME_MODE_PREVIOUS", *previousMode},
           {"POLLEN_DESKTOP_THEME_MODE_CONFIGURED", configuredMode}}
      );
    }
  }

  void AppThemeSync::onConfigReload() {
    applyAppStyles(m_config, m_gtk, m_qt);
    // Enabling the key alone leaves the template inputs unchanged, so no application would
    // carry the write; sync the current mode directly.
    const bool current = m_config.config().theme.syncColorScheme;
    if (current == m_lastSyncColorScheme) {
      return;
    }
    m_lastSyncColorScheme = current;
    if (current) {
      syncGSettingsColorScheme(m_theme.resolvedMode());
    }
  }

  void AppThemeSync::onWallpaperChange() {
    if (!m_wallpaperChangeInProgress()) {
      return;
    }
    m_templates.setHeld(true);
    if (m_templateHoldTimer.active()) {
      return; // the cap counts from the first change of the hold
    }
    const auto deadline = std::chrono::steady_clock::now() + kTemplateHoldLimit;
    m_templateHoldTimer.startRepeating(kTemplateHoldPoll, [this, deadline] {
      if (m_wallpaperChangeInProgress() && std::chrono::steady_clock::now() < deadline) {
        return;
      }
      m_templateHoldTimer.stop();
      m_templates.setHeld(false);
    });
  }

} // namespace pollen::desktop::theme
