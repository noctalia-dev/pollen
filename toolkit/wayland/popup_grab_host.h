#pragma once

struct wl_surface;

// Observes the lifetime of grabbing popups without replacing the compositor's xdg_popup_grab.
class PopupGrabHost {
public:
  virtual ~PopupGrabHost() = default;

  virtual void registerPopupSurface(wl_surface* surface) = 0;
  virtual void unregisterPopupSurface(wl_surface* surface) = 0;
};
