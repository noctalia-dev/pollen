#pragma once

#include "login/shared.h"

#include <cstdint>

class WaylandConnection;
struct wl_surface;
struct wl_buffer;

namespace greeter {
  // A login-only client cursor. The session compositor continues to own the lock-screen theme.
  class LoginPointer {
  public:
    LoginPointer(WaylandConnection& connection, const PointerImages& images);
    ~LoginPointer();
    LoginPointer(const LoginPointer&) = delete;
    LoginPointer& operator=(const LoginPointer&) = delete;
    void enter(std::uint32_t serial);
    void leave();
    void setShape(std::uint32_t serial, std::uint32_t shape);

  private:
    WaylandConnection& m_wayland;
    const PointerImages& m_images;
    std::vector<wl_buffer*> m_buffers;
    wl_surface* m_surface = nullptr;
    std::uint32_t m_enterSerial = 0;
    std::uint32_t m_shape = 0;
  };
} // namespace greeter
