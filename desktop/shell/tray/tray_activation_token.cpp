#include "shell/tray/tray_activation_token.h"

#include "shell/bar/bar.h"
#include "shell/panel/panel_manager.h"
#include "shell/tray/tray_menu.h"
#include "umbriel/compositor_platform.h"

namespace tray {

  std::string requestActivationToken(
      CompositorPlatform& platform, const PanelManager& panels, const TrayMenu& menu, const Bar& bar,
      std::uint32_t serial
  ) {
    if (!platform.hasXdgActivation()) {
      return std::string{};
    }
    wl_surface* drawerSurface = nullptr;
    if (const auto drawer = panels.popupParentContextForPanel("tray-drawer");
        drawer.has_value() && drawer->surface != nullptr) {
      drawerSurface = drawer->surface;
    }

    // Track the surface the click actually originated from. A click on a tray
    // menu popup counts as a click on the bar or drawer surface the menu was
    // anchored to, not on the transient popup itself.
    wl_surface* sourceSurface = platform.lastPointerSurface();
    if (menu.ownsSurface(sourceSurface)) {
      sourceSurface = menu.parentSurface();
    }
    const bool clickFromDrawer = drawerSurface != nullptr && sourceSurface == drawerSurface;

    // A drawer popup (menu/submenu) can own the keyboard instead of the drawer
    // surface itself; both count as the drawer owning focus.
    wl_surface* keyboardSurface = platform.lastKeyboardSurface();
    const bool drawerOwnsFocus = drawerSurface != nullptr
        && (keyboardSurface == drawerSurface
            || (menu.ownsSurface(keyboardSurface) && menu.parentSurface() == drawerSurface));

    if (clickFromDrawer && drawerOwnsFocus) {
      sourceSurface = drawerSurface;
    } else if (sourceSurface == nullptr || !bar.popupParentContextForSurface(sourceSurface).has_value()) {
      // Transient surfaces (tray menu popups, tray drawer without focus) are
      // destroyed right after dispatching the D-Bus event. Destroying a token's
      // source surface clears it from the token before the app can redeem it,
      // so prefer the surviving bar surface on that output.
      wl_output* output = menu.output();
      if (output == nullptr) {
        output = platform.wayland().lastPointerOutput();
      }
      if (const auto context = bar.preferredPopupParentContext(output);
          context.has_value() && context->surface != nullptr) {
        sourceSurface = context->surface;
      }
    }
    return platform.requestActivationToken(sourceSurface, serial);
  }

} // namespace tray
