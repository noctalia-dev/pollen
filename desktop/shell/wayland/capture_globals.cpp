#include "shell/wayland/capture_globals.h"

#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "shell/wayland/foreign_toplevels.h"
#include "umbriel-capture-scale-v1-client-protocol.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <glib.h>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <wayland-client.h>

struct ImageCaptureGlobals::Managers {
  ext_image_copy_capture_manager_v1* copy = nullptr;
  ext_foreign_toplevel_image_capture_source_manager_v1* sources = nullptr;

  ~Managers() {
    if (copy) {
      ext_image_copy_capture_manager_v1_destroy(copy);
    }
    if (sources) {
      ext_foreign_toplevel_image_capture_source_manager_v1_destroy(sources);
    }
  }

  void bind(wl_registry* registry, std::uint32_t name, std::string_view interface) {
    if (interface == ext_image_copy_capture_manager_v1_interface.name) {
      copy = static_cast<ext_image_copy_capture_manager_v1*>(
          wl_registry_bind(registry, name, &ext_image_copy_capture_manager_v1_interface, 1)
      );
    } else if (interface == ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) {
      sources = static_cast<ext_foreign_toplevel_image_capture_source_manager_v1*>(
          wl_registry_bind(registry, name, &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1)
      );
    }
  }

  void start(Stream& stream, wl_shm* shm, ext_foreign_toplevel_handle_v1* window) const {
    if (copy && sources && shm && window) {
      auto* source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(sources, window);
      auto* session = ext_image_copy_capture_manager_v1_create_session(copy, source, 0);
      ext_image_capture_source_v1_destroy(source);
      stream.start(shm, session);
    }
  }
};

// A window can disappear between a scale request and its delivery. Umbriel v1
// treats that as a fatal protocol error, so keep it off the desktop connection.
// All visible previews share one asynchronous connection until the last closes.
struct ImageCaptureGlobals::Scaled {
  std::unique_ptr<wl_display, decltype(&wl_display_disconnect)> display{
      wl_display_connect(nullptr), wl_display_disconnect
  };
  wl_registry* registry = nullptr;
  wl_shm* shm = nullptr;
  Managers managers;
  WaylandExtForeignToplevels windows;
  umbriel_capture_scale_manager_v1* scales = nullptr;
  std::unordered_map<std::string, umbriel_capture_scale_v1*> controls;
  std::unordered_set<Stream*> streams;
  std::unordered_set<Stream*> pending;
  bool polled = false;

  Scaled() {
    static constexpr wl_registry_listener listener{
        .global =
            [](void* data, wl_registry* reg, std::uint32_t name, const char* type, std::uint32_t) {
              auto& self = *static_cast<Scaled*>(data);
              const std::string_view interface(type);
              if (interface == wl_shm_interface.name) {
                self.shm = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
              } else if (interface == ext_foreign_toplevel_list_v1_interface.name) {
                self.windows.bind(
                    static_cast<ext_foreign_toplevel_list_v1*>(
                        wl_registry_bind(reg, name, &ext_foreign_toplevel_list_v1_interface, 1)
                    ),
                    nullptr
                );
              } else if (interface == umbriel_capture_scale_manager_v1_interface.name) {
                self.scales = static_cast<umbriel_capture_scale_manager_v1*>(
                    wl_registry_bind(reg, name, &umbriel_capture_scale_manager_v1_interface, 1)
                );
              } else {
                self.managers.bind(reg, name, interface);
              }
            },
        .global_remove = [](void*, wl_registry*, std::uint32_t) {}
    };
    if (display) {
      registry = wl_display_get_registry(display.get());
      wl_registry_add_listener(registry, &listener, this);
    }
  }

  ~Scaled() {
    for (const auto& [_, control] : controls) {
      umbriel_capture_scale_v1_destroy(control);
    }
    if (scales) {
      umbriel_capture_scale_manager_v1_destroy(scales);
    }
    windows.cleanup();
    if (shm) {
      wl_shm_destroy(shm);
    }
    if (registry) {
      wl_registry_destroy(registry);
    }
  }

  void startPending() {
    static constexpr umbriel_capture_scale_v1_listener listener{
        .closed = [](void* data, umbriel_capture_scale_v1* control) {
          auto& self = *static_cast<Scaled*>(data);
          std::erase_if(self.controls, [control](const auto& entry) { return entry.second == control; });
          umbriel_capture_scale_v1_destroy(control);
        }
    };
    std::erase_if(pending, [&](Stream* stream) {
      auto* window = windows.extHandleForIdentifier(stream->identifier);
      if (!window) {
        return false;
      }
      // A client must opt in before its first source, and cannot opt in
      // again when a scrolled-out card comes back into view.
      if (scales) {
        auto [it, inserted] = controls.try_emplace(stream->identifier);
        if (inserted) {
          it->second = umbriel_capture_scale_manager_v1_get_toplevel_scale(scales, window, stream->factor);
          umbriel_capture_scale_v1_add_listener(it->second, &listener, this);
        } else {
          umbriel_capture_scale_v1_set_scale(it->second, stream->factor);
        }
      }
      managers.start(*stream, shm, window);
      return true;
    });
  }
};

ImageCaptureGlobals::ImageCaptureGlobals(WaylandConnection& connection)
    : m_connection(connection), m_native(std::make_unique<Managers>()) {}
ImageCaptureGlobals::~ImageCaptureGlobals() = default;

void ImageCaptureGlobals::onGlobal(
    wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t
) {
  if (interface == umbriel_capture_scale_manager_v1_interface.name) {
    m_hasScale = true;
  }
  m_native->bind(registry, name, interface);
}

void ImageCaptureGlobals::attach(Stream& stream) {
  if (m_hasScale) {
    if (!m_scaled) {
      m_scaled = std::make_unique<Scaled>();
    }
    if (m_scaled->display) {
      m_scaled->streams.insert(&stream);
      m_scaled->pending.insert(&stream);
      return;
    }
    m_scaled.reset();
  }
  auto* window = m_connection.extension<ForeignToplevels>().extHandleForIdentifier(stream.identifier);
  m_native->start(stream, m_connection.shm(), window);
}

void ImageCaptureGlobals::detach(Stream& stream) {
  if (m_scaled) {
    m_scaled->pending.erase(&stream);
    m_scaled->streams.erase(&stream);
    if (m_scaled->streams.empty()) {
      m_scaled.reset();
    }
  }
}

bool ImageCaptureGlobals::rescale(Stream& stream, std::int32_t factor) {
  if (!m_scaled || factor == stream.factor || !m_scaled->streams.contains(&stream)) {
    return false;
  }
  const auto it = m_scaled->controls.find(stream.identifier);
  if (it == m_scaled->controls.end()) {
    return false;
  }
  stream.factor = factor;
  umbriel_capture_scale_v1_set_scale(it->second, factor);
  return true;
}

void ImageCaptureGlobals::disconnected() {
  auto failed = std::move(m_scaled);
  for (auto* stream : failed->streams) {
    stream->fail();
  }
}

void ImageCaptureGlobals::doAddPollFds(std::vector<pollfd>& fds) {
  if (!m_scaled) {
    return;
  }
  m_scaled->startPending();
  auto* display = m_scaled->display.get();
  short events = POLLIN;
  if (wl_display_flush(display) < 0) {
    if (errno != EAGAIN) {
      disconnected();
      return;
    }
    events |= POLLOUT;
  }
  fds.push_back({wl_display_get_fd(display), events, 0});
  m_scaled->polled = true;
}

void ImageCaptureGlobals::dispatch(const std::vector<pollfd>& fds, std::size_t index) {
  // An input event may already have replaced the popup and reused the same fd.
  if (!m_scaled || !m_scaled->polled) {
    return;
  }
  const auto events = fds[index].revents;
  if ((events & (POLLERR | POLLHUP | POLLNVAL))
      || ((events & POLLIN) && wl_display_dispatch(m_scaled->display.get()) < 0)) {
    disconnected();
  }
}

bool ImageCaptureGlobals::resizeAsync(std::function<void()> job) {
  using Job = std::function<void()>;
  if (!m_workers) {
    m_workers = g_thread_pool_new(
        [](void* data, void*) {
          std::unique_ptr<Job> task(static_cast<Job*>(data));
          (*task)();
        },
        nullptr, 2, false, nullptr
    );
  }
  if (!m_workers) {
    return false;
  }
  // GLib queues the job even when it fails to start an additional worker.
  return g_thread_pool_push(m_workers, new Job(std::move(job)), nullptr);
}

void ImageCaptureGlobals::releaseGlobals() {
  if (m_workers) {
    g_thread_pool_free(m_workers, false, true);
    m_workers = nullptr;
  }
  m_scaled.reset();
  m_native.reset();
}
