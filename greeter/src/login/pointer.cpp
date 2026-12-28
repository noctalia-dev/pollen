#include "login/pointer.h"

#include "cursor-shape-v1-client-protocol.h"
#include "pollen-desktop-ipc/login.h"
#include "wayland/wayland_connection.h"

#include <glib/gstdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

namespace greeter {
  namespace {
    wl_buffer* buffer(wl_shm* shm, const PointerFrame& frame) {
      g_autofd int fd = memfd_create("pollen-login-pointer", MFD_CLOEXEC);
      gsize bytes = 0;
      const auto* pixels = g_bytes_get_data(frame.pixels.get(), &bytes);
      if (fd < 0 || write(fd, pixels, bytes) != static_cast<ssize_t>(bytes)) {
        return nullptr;
      }
      auto* pool = wl_shm_create_pool(shm, fd, static_cast<int>(bytes));
      if (!pool) {
        return nullptr;
      }
      const auto width = static_cast<int>(frame.width);
      auto* result =
          wl_shm_pool_create_buffer(pool, 0, width, static_cast<int>(frame.height), width * 4, WL_SHM_FORMAT_ARGB8888);
      wl_shm_pool_destroy(pool);
      return result;
    }
  } // namespace

  LoginPointer::LoginPointer(WaylandConnection& connection, const PointerImages& images)
      : m_wayland(connection), m_images(images) {
    if (images.size() != pollen::login::pointerCount || !connection.shm() || !connection.compositor()) {
      return;
    }
    for (const auto& frame : images) {
      auto* image = buffer(connection.shm(), frame);
      if (!image) {
        return;
      }
      m_buffers.push_back(image);
    }
    m_surface = wl_compositor_create_surface(connection.compositor());
  }

  LoginPointer::~LoginPointer() {
    if (m_surface) {
      wl_surface_destroy(m_surface);
    }
    for (auto* image : m_buffers) {
      wl_buffer_destroy(image);
    }
  }

  void LoginPointer::enter(std::uint32_t serial) {
    m_enterSerial = serial;
    m_shape = 0;
    setShape(serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  }

  void LoginPointer::leave() { m_enterSerial = 0; }

  void LoginPointer::setShape(std::uint32_t serial, std::uint32_t shape) {
    if (!m_surface) {
      m_wayland.setCursorShape(serial, shape);
      return;
    }
    if (!m_enterSerial || !m_wayland.pointer() || shape == m_shape) {
      return;
    }
    const unsigned index = shape == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER ? 1U
        : shape == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT                     ? 2U
                                                                            : 0U;
    const auto& frame = m_images.at(index);
    wl_pointer_set_cursor(
        m_wayland.pointer(), m_enterSerial, m_surface, static_cast<int>(frame.x), static_cast<int>(frame.y)
    );
    wl_surface_attach(m_surface, m_buffers.at(index), 0, 0);
    wl_surface_damage(m_surface, 0, 0, static_cast<int>(frame.width), static_cast<int>(frame.height));
    wl_surface_commit(m_surface);
    m_shape = shape;
  }
} // namespace greeter
