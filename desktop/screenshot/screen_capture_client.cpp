#include "screenshot/screen_capture_client.h"

#include "screenshot/options.h"
#include "umbriel-screen-capture-v1-client-protocol.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <wayland-client.h>

namespace screenshot {

  namespace {
    bool sealedFile(int fd, std::size_t bytes) {
      constexpr int required = F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_WRITE;
      const int seals = fcntl(fd, F_GET_SEALS);
      struct stat status{};
      return seals >= 0
          && (seals & required) == required
          && fstat(fd, &status) == 0
          && status.st_size == static_cast<off_t>(bytes);
    }

    bool readImage(int fd, RgbaImage& image, std::size_t start) {
      image.rgba.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4);
      std::size_t offset = 0;
      while (offset < image.rgba.size()) {
        const auto count =
            pread(fd, image.rgba.data() + offset, image.rgba.size() - offset, static_cast<off_t>(start + offset));
        if (count < 0 && errno == EINTR) {
          continue;
        }
        if (count <= 0) {
          return false;
        }
        offset += static_cast<std::size_t>(count);
      }
      return true;
    }
  } // namespace

  void ScreenCaptureClient::onGlobal(
      wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version
  ) {
    if (interface == umbriel_screenshot_handler_v1_interface.name) {
      bindHandler(registry, name);
      return;
    }
    if (version < 1 || m_manager != nullptr || interface != umbriel_screen_capture_manager_v1_interface.name) {
      return;
    }
    static constexpr umbriel_screen_capture_manager_v1_listener listener{
        .frame =
            [](void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial, const char* output,
               std::uint32_t width, std::uint32_t height) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              if (self.current(serial)) {
                self.addFrame(output, width, height);
              }
            },
        .cursor =
            [](void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial, int fd, std::int32_t x,
               std::int32_t y, std::uint32_t width, std::uint32_t height) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              if (self.current(serial)) {
                if (self.m_parts.empty()
                    || self.m_parts.back().cursor.visible
                    || width == 0
                    || height == 0
                    || width > 1024
                    || height > 1024
                    || !sealedFile(fd, width * height * 4U)) {
                  self.m_invalid = true;
                } else {
                  auto& cursor = self.m_parts.back().cursor;
                  cursor.visible = true;
                  cursor.x = x;
                  cursor.y = y;
                  cursor.image.width = static_cast<int>(width);
                  cursor.image.height = static_cast<int>(height);
                  if (!readImage(fd, cursor.image, 0)) {
                    self.m_invalid = true;
                  }
                }
              }
              close(fd);
            },
        .ready =
            [](void* data, umbriel_screen_capture_manager_v1* manager, std::uint32_t serial, int fd,
               std::uint32_t action) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              const bool validAction = action == UMBRIEL_SCREEN_CAPTURE_MANAGER_V1_ACTION_DEFAULT
                  || (self.m_kind == Kind::Region
                      && (action == UMBRIEL_SCREEN_CAPTURE_MANAGER_V1_ACTION_COPY
                          || action == UMBRIEL_SCREEN_CAPTURE_MANAGER_V1_ACTION_SAVE));
              auto capture = self.current(serial) && validAction
                  ? self.importFrames(fd, static_cast<ConfirmAction>(action))
                  : std::nullopt;
              close(fd);
              umbriel_screen_capture_manager_v1_release(manager);
              if (capture) {
                self.complete(serial, std::move(*capture));
              } else {
                self.complete(serial, std::unexpected(Failure::Failed));
              }
            },
        .color =
            [](void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial, std::uint32_t rgb) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              if (self.m_kind == Kind::PickColor && rgb <= 0xffffffU) {
                self.complete(serial, PickedColor{rgb});
              } else {
                self.complete(serial, std::unexpected(Failure::Failed));
              }
            },
        .cancelled =
            [](void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial) {
              static_cast<ScreenCaptureClient*>(data)->complete(serial, std::unexpected(Failure::Cancelled));
            },
        .failed = [](
                      void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial
                  ) { static_cast<ScreenCaptureClient*>(data)->complete(serial, std::unexpected(Failure::Failed)); },
        .region =
            [](void* data, umbriel_screen_capture_manager_v1*, std::uint32_t serial, std::int32_t x, std::int32_t y,
               std::int32_t width, std::int32_t height) {
              auto* self = static_cast<ScreenCaptureClient*>(data);
              if (self->m_pending && self->m_serial == serial) {
                self->m_region = Region{x, y, width, height};
              }
            },
    };
    m_name = name;
    m_manager = static_cast<umbriel_screen_capture_manager_v1*>(
        wl_registry_bind(registry, name, &umbriel_screen_capture_manager_v1_interface, std::min(version, 2U))
    );
    umbriel_screen_capture_manager_v1_add_listener(m_manager, &listener, this);
  }

  void ScreenCaptureClient::bindHandler(wl_registry* registry, std::uint32_t name) {
    if (m_actionHandler != nullptr) {
      return;
    }
    static constexpr umbriel_screenshot_handler_v1_listener listener{
        .unavailable =
            [](void* data, umbriel_screenshot_handler_v1* handler) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              umbriel_screenshot_handler_v1_destroy(handler);
              self.m_actionHandler = nullptr;
              self.m_handlerRefused = true;
              if (self.m_handler.unavailable) {
                self.m_handler.unavailable();
              }
            },
        .started =
            [](void* data, umbriel_screenshot_handler_v1*, std::uint32_t serial, std::uint32_t kind,
               std::uint32_t locked) {
              auto& self = *static_cast<ScreenCaptureClient*>(data);
              // Umbriel runs one capture at a time and fails a request that crossed this event.
              self.complete(self.m_serial, std::unexpected(Failure::Failed));
              self.begin(serial, static_cast<Kind>(kind));
              if (self.m_handler.started) {
                self.m_handler.started(locked != 0);
              }
            },
    };
    m_handlerName = name;
    m_actionHandler = static_cast<umbriel_screenshot_handler_v1*>(
        wl_registry_bind(registry, name, &umbriel_screenshot_handler_v1_interface, 1)
    );
    umbriel_screenshot_handler_v1_add_listener(m_actionHandler, &listener, this);
  }

  void ScreenCaptureClient::setHandler(Handler handler) {
    m_handler = std::move(handler);
    if (m_handlerRefused && m_handler.unavailable) {
      m_handler.unavailable();
    }
  }

  void ScreenCaptureClient::handleActions(const CaptureOptions& options, Region initial) {
    if (m_actionHandler == nullptr || m_manager == nullptr) {
      return;
    }
    umbriel_screenshot_handler_v1_set_options(
        m_actionHandler, m_manager, options.confirmRegion, options.freezeScreen, initial.x, initial.y, initial.width,
        initial.height, static_cast<std::uint32_t>(options.regionModifier),
        wl_fixed_from_double(options.regionBorderWidth), wl_fixed_from_double(options.regionDimOpacity),
        options.showRegionHint, options.showRegionDimensions
    );
  }

  void ScreenCaptureClient::begin(std::uint32_t serial, Kind kind) {
    m_serial = serial;
    m_kind = kind;
    m_pending = true;
  }

  void ScreenCaptureClient::onGlobalRemove(std::uint32_t name) {
    if (name == m_name || name == m_handlerName) {
      releaseGlobals();
    }
  }

  void ScreenCaptureClient::releaseGlobals() {
    if (m_actionHandler != nullptr) {
      umbriel_screenshot_handler_v1_destroy(std::exchange(m_actionHandler, nullptr));
    }
    if (m_manager != nullptr) {
      umbriel_screen_capture_manager_v1_destroy(std::exchange(m_manager, nullptr));
    }
    if (m_pending) {
      complete(m_serial, std::unexpected(Failure::Cancelled));
    }
  }

  void ScreenCaptureClient::setCompletion(Completion completion) { m_completion = std::move(completion); }

  bool ScreenCaptureClient::request(
      Kind kind, const std::string& connector, const CaptureOptions& options, Region initial,
      ext_foreign_toplevel_handle_v1* window
  ) {
    if (!enabled() || m_pending || !m_completion) {
      return false;
    }
    // Umbriel numbers the captures it starts itself from 0x80000000.
    m_requestSerial = m_requestSerial % 0x7fffffffU + 1;
    const bool confirm = options.confirmRegion;
    const bool freeze = options.freezeScreen;
    if (kind == Kind::Region
        && umbriel_screen_capture_manager_v1_get_version(m_manager)
            >= UMBRIEL_SCREEN_CAPTURE_MANAGER_V1_CAPTURE_REGION_SINCE_VERSION) {
      umbriel_screen_capture_manager_v1_capture_region(
          m_manager, m_requestSerial, confirm, freeze, initial.x, initial.y, initial.width, initial.height,
          static_cast<std::uint32_t>(options.regionModifier), wl_fixed_from_double(options.regionBorderWidth),
          wl_fixed_from_double(options.regionDimOpacity), options.showRegionHint, options.showRegionDimensions
      );
    } else {
      umbriel_screen_capture_manager_v1_capture(
          m_manager, m_requestSerial, static_cast<std::uint32_t>(kind), connector.c_str(), window, confirm ? 1U : 0U,
          freeze ? 1U : 0U, initial.x, initial.y, initial.width, initial.height
      );
    }
    begin(m_requestSerial, kind);
    return true;
  }

  void ScreenCaptureClient::addFrame(const char* output, std::uint32_t width, std::uint32_t height) {
    constexpr std::size_t maxPixels = 64U * 1024U * 1024U;
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    const bool batch = m_kind == Kind::Outputs;
    if (pixels == 0
        || pixels > maxPixels - m_bytes / 4
        || m_parts.size() >= 64
        || batch != (*output != '\0')
        || (!batch && !m_parts.empty())
        || std::ranges::find(m_parts, output, &Part::output) != m_parts.end()) {
      m_invalid = true;
      return;
    }
    m_bytes += static_cast<std::size_t>(pixels * 4);
    m_parts.push_back(
        {.output = output, .image = {.width = static_cast<int>(width), .height = static_cast<int>(height)}}
    );
  }

  std::optional<Capture> ScreenCaptureClient::importFrames(int fd, ConfirmAction action) {
    if (m_invalid || m_parts.empty() || m_kind == Kind::PickColor || !sealedFile(fd, m_bytes)) {
      return std::nullopt;
    }
    CapturedOutputs outputs;
    std::size_t offset = 0;
    for (auto& part : m_parts) {
      if (!readImage(fd, part.image, offset)) {
        return std::nullopt;
      }
      offset += part.image.rgba.size();
      if (m_kind != Kind::Outputs) {
        return CapturedFrame{.image = std::move(part.image), .cursor = std::move(part.cursor), .action = action};
      }
      const auto& known = m_wayland.outputs();
      const auto output = std::ranges::find(known, part.output, &WaylandOutput::connectorName);
      if (output == known.end() || !output->output) {
        return std::nullopt;
      }
      outputs.frozen.push_back(
          {.output = output->output, .image = composeCapturedCursor(std::move(part.image), std::move(part.cursor))}
      );
    }
    return outputs;
  }

  void ScreenCaptureClient::complete(std::uint32_t serial, std::expected<Capture, Failure> result) {
    if (!current(serial)) {
      return;
    }
    m_pending = false;
    m_parts.clear();
    m_bytes = 0;
    m_invalid = false;
    auto region = std::exchange(m_region, std::nullopt);
    if (m_completion) {
      m_completion(m_kind, region, std::move(result));
    }
  }

} // namespace screenshot
