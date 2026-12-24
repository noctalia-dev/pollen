#include "shell/bar/widgets/workspaces/focused_app.h"

#include "config/config_service.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/wayland/foreign_toplevels.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace shell::workspaces {
  FocusedApp::FocusedApp(
      const umbriel::DesktopState& platform, const ConfigService& config, wl_output* output, bool colorize,
      std::function<void()> iconReady
  )
      : m_platform(platform), m_config(config), m_output(output), m_colorize(colorize),
        m_iconReady(std::move(iconReady)) {}

  bool FocusedApp::update() {
    const auto active = window();
    auto appId = active ? active->appId : std::string{};
    auto icon = active ? active->icon : ToplevelIcon{};
    if (!m_iconState.update(m_config.config().shell.appIconSource) && appId == m_appId && icon == m_windowIcon) {
      return false;
    }
    m_appId = std::move(appId);
    m_windowIcon = std::move(icon);
    return true;
  }

  void FocusedApp::draw(Renderer& renderer, Image& image, ResolvedAppIcon& shown, float size, bool reload) {
    image.setAppIconColorization(effectiveShellAppIconColorizationTint(m_config.config().shell, m_colorize));

    const auto active = window();
    const auto icon = !active ? ResolvedAppIcon{}
                              : m_resolver.resolveAppIcon(
                                    {
                                        .appId = active->appId,
                                        .windowIcon = active->icon.name,
                                        .windowPixels = active->icon.pixels,
                                        .source = m_config.config().shell.appIconSource,
                                    },
                                    static_cast<int>(std::round(size * std::max(1.0F, renderer.renderScale())))
                                );
    if (!reload && icon == shown) {
      return;
    }
    shown = icon;
    if (!icon.empty()) {
      image.setAsyncReadyCallback(m_iconReady);
      image.setSourceAppIcon(renderer, icon, static_cast<int>(std::round(size)));
    } else {
      image.clear(renderer);
    }
  }

  std::optional<ActiveToplevel> FocusedApp::window() const {
    auto active = m_platform.wayland().extension<ForeignToplevels>().activeToplevel();
    if (!active.has_value() || active->appId.empty()) {
      return {};
    }
    wl_output* const toplevelOutput = m_platform.wayland().extension<ForeignToplevels>().activeToplevelOutput();
    if (toplevelOutput != nullptr && m_output != nullptr && toplevelOutput != m_output) {
      return {};
    }
    return active;
  }
} // namespace shell::workspaces
