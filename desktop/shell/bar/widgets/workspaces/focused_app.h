#pragma once

#include "icons/app_icon_state.h"
#include "icons/icon_resolver.h"
#include "shell/wayland/wayland_toplevels.h"
#include "umbriel/desktop_state.h"

#include <functional>
#include <optional>
#include <string>

class ConfigService;
class Image;
class Renderer;

namespace shell::workspaces {
  // The focused window on the bar's output, whose icon the focused pill shows.
  class FocusedApp {
  public:
    // `iconReady` runs once an icon that loads in the background has its texture.
    FocusedApp(
        const umbriel::DesktopState& platform, const ConfigService& config, wl_output* output, bool colorize,
        std::function<void()> iconReady
    );

    // Whether the app or its icon changed since the last call.
    bool update();
    bool present() const { return window().has_value(); }
    // `shown` is the icon `image` holds. An unchanged icon is only loaded again when `reload` is set.
    void draw(Renderer& renderer, Image& image, ResolvedAppIcon& shown, float size, bool reload);

  private:
    std::optional<ActiveToplevel> window() const;

    const umbriel::DesktopState& m_platform;
    const ConfigService& m_config;
    wl_output* m_output;
    bool m_colorize;
    std::function<void()> m_iconReady;
    IconResolver m_resolver;
    AppIconState m_iconState;
    std::string m_appId;
    ToplevelIcon m_windowIcon;
  };
} // namespace shell::workspaces
