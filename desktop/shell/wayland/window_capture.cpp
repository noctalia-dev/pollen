#include "shell/wayland/window_capture.h"

#include "core/deferred_call.h"
#include "core/timer_manager.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "render/core/image_orientation.h"
#include "render/core/image_resize.h"
#include "shell/wayland/capture_globals.h"
#include "shell/wayland/capture_scale.h"
#include "wayland/wayland_connection.h"

#include <array>
#include <chrono>
#include <glib/gstdio.h>
#include <optional>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>
#include <wayland-client.h>

namespace {
  using SessionHandle = ext_image_copy_capture_session_v1;
  using Frame = ext_image_copy_capture_frame_v1;
  constexpr auto kFrameInterval = std::chrono::milliseconds(100);

  struct Format {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t shm = 0;
    std::optional<ResizeSourceLayout> layout;
    bool operator==(const Format&) const = default;
  };

  std::optional<ResizeSourceLayout> layoutFor(std::uint32_t format) {
    switch (format) {
    case WL_SHM_FORMAT_ARGB8888:
      return ResizeSourceLayout::BgraPremultiplied;
    case WL_SHM_FORMAT_XRGB8888:
      return ResizeSourceLayout::Bgrx;
    case WL_SHM_FORMAT_ABGR8888:
      return ResizeSourceLayout::RgbaPremultiplied;
    case WL_SHM_FORMAT_XBGR8888:
      return ResizeSourceLayout::Rgbx;
    default:
      return std::nullopt;
    }
  }

  RgbaImage thumbnail(const std::uint8_t* pixels, Format format, ImageExtent limit, std::uint32_t transform) {
    constexpr std::array orientations{ImageOrientation::Normal,           ImageOrientation::Rotate90,
                                      ImageOrientation::Rotate180,        ImageOrientation::Rotate270,
                                      ImageOrientation::MirrorHorizontal, ImageOrientation::Transverse,
                                      ImageOrientation::MirrorVertical,   ImageOrientation::Transpose};
    if (transform >= orientations.size()) {
      return {};
    }
    if (transform % 2 != 0) {
      std::swap(limit.width, limit.height);
    }
    const int w = static_cast<int>(format.width);
    const int h = static_cast<int>(format.height);
    const auto [width, height] = fitImageWithin(w, h, limit.width, limit.height);
    RgbaImage image{width, height, resizeToRgba(pixels, w, h, *format.layout, width, height)};
    applyImageOrientation(image.rgba, image.width, image.height, orientations[transform]);
    return image;
  }
} // namespace

struct WindowCapture::Session final : ImageCaptureGlobals::Stream {
  ImageCaptureGlobals& globals;
  wl_shm* shm = nullptr;
  SessionHandle* handle = nullptr;
  ImageExtent limit;
  OnImage onImage;
  Timer timer;
  Frame* frame = nullptr;
  Format pending, requested, allocated;
  wl_buffer* buffer = nullptr;
  std::shared_ptr<std::uint8_t> pixels;
  std::uint32_t transform = 0;
  bool processing = false;
  bool adjusting = false;
  std::shared_ptr<int> lifetime = std::make_shared<int>(0);

  Session(
      ImageCaptureGlobals& managers, std::string_view id, ImageExtent source, double sourceScale, ImageExtent size,
      OnImage callback
  )
      : Stream(id, window_capture::scaleFor(source.width * sourceScale, source.height * sourceScale, size)),
        globals(managers), limit(size), onImage(std::move(callback)) {}

  void start(wl_shm* memory, SessionHandle* session) override {
    shm = memory;
    handle = session;
    static constexpr ext_image_copy_capture_session_v1_listener listener{
        .buffer_size =
            [](void* data, SessionHandle*, std::uint32_t w, std::uint32_t h) {
              auto& next = static_cast<Session*>(data)->pending;
              next.width = w;
              next.height = h;
            },
        .shm_format =
            [](void* data, SessionHandle*, std::uint32_t format) {
              auto& next = static_cast<Session*>(data)->pending;
              if (!next.layout && (next.layout = layoutFor(format))) {
                next.shm = format;
              }
            },
        .dmabuf_device = [](void*, SessionHandle*, wl_array*) {},
        .dmabuf_format = [](void*, SessionHandle*, std::uint32_t, wl_array*) {},
        .done =
            [](void* data, SessionHandle*) {
              auto& self = *static_cast<Session*>(data);
              self.requested = std::exchange(self.pending, {});
              if (self.adjusting) {
                self.timer.stop();
              }
              if (!self.frame && !self.processing && !self.timer.active()) {
                self.capture();
              }
            },
        .stopped = [](void* data, SessionHandle*) { static_cast<Session*>(data)->fail(); }
    };
    ext_image_copy_capture_session_v1_add_listener(handle, &listener, this);
  }
  ~Session() {
    stop();
    globals.detach(*this);
  }

  void stop() {
    lifetime.reset();
    timer.stop();
    if (frame) {
      ext_image_copy_capture_frame_v1_destroy(std::exchange(frame, nullptr));
    }
    if (handle) {
      ext_image_copy_capture_session_v1_destroy(std::exchange(handle, nullptr));
    }
    if (buffer) {
      wl_buffer_destroy(std::exchange(buffer, nullptr));
    }
    pixels.reset();
  }

  void fail() override {
    stop();
    onImage({});
  }

  bool allocate() {
    // Bound the footprint of full-resolution SHM buffers even for oversized windows.
    const std::uint64_t count = static_cast<std::uint64_t>(requested.width) * requested.height;
    if (!requested.layout || count == 0 || count > 4096ULL * 4096) {
      return false;
    }
    const auto size = static_cast<int>(count * 4);
    g_autofd int fd = memfd_create("pollen-window-preview", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, size) < 0) {
      return false;
    }
    auto* mapping = mmap(nullptr, static_cast<std::size_t>(size), PROT_READ, MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
      return false;
    }
    pixels = {static_cast<std::uint8_t*>(mapping), [size](auto* ptr) { munmap(ptr, static_cast<std::size_t>(size)); }};
    if (buffer) {
      wl_buffer_destroy(buffer);
    }
    allocated = requested;
    const int width = static_cast<int>(allocated.width);
    auto* pool = wl_shm_create_pool(shm, fd, size);
    buffer = wl_shm_pool_create_buffer(pool, 0, width, static_cast<int>(allocated.height), width * 4, allocated.shm);
    wl_shm_pool_destroy(pool);
    return buffer != nullptr;
  }

  void schedule() {
    timer.start(kFrameInterval, [this] { capture(); });
  }

  void capture() {
    static constexpr ext_image_copy_capture_frame_v1_listener listener{
        .transform = [](void* data, Frame*, std::uint32_t value) { static_cast<Session*>(data)->transform = value; },
        .damage = [](void*, Frame*, std::int32_t, std::int32_t, std::int32_t, std::int32_t) {},
        .presentation_time = [](void*, Frame*, std::uint32_t, std::uint32_t, std::uint32_t) {},
        .ready = [](void* data, Frame*) { static_cast<Session*>(data)->ready(); },
        .failed =
            [](void* data, Frame*, std::uint32_t reason) {
              auto& self = *static_cast<Session*>(data);
              if (reason == EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS
                  && self.requested != self.allocated) {
                ext_image_copy_capture_frame_v1_destroy(std::exchange(self.frame, nullptr));
                self.schedule();
              } else {
                self.fail();
              }
            }
    };
    const bool fresh = !buffer || allocated != requested;
    // Window resizes and output moves can change the native resolution.
    // Resume on the new constraints. The timer also covers a scale change
    // that rounds to the same buffer size and produces no new constraints.
    if (fresh
        && !adjusting
        && globals.rescale(*this, window_capture::scaleFor(requested.width, requested.height, limit, factor))) {
      adjusting = true;
      schedule();
      return;
    }
    adjusting = false;
    if (fresh && !allocate()) {
      fail();
      return;
    }
    transform = WL_OUTPUT_TRANSFORM_NORMAL;
    frame = ext_image_copy_capture_session_v1_create_frame(handle);
    ext_image_copy_capture_frame_v1_add_listener(frame, &listener, this);
    ext_image_copy_capture_frame_v1_attach_buffer(frame, buffer);
    if (fresh) {
      ext_image_copy_capture_frame_v1_damage_buffer(
          frame, 0, 0, static_cast<int>(allocated.width), static_cast<int>(allocated.height)
      );
    }
    ext_image_copy_capture_frame_v1_capture(frame);
  }

  void ready() {
    ext_image_copy_capture_frame_v1_destroy(std::exchange(frame, nullptr));
    // The worker retains only the mapping. Don't reuse it for another frame until
    // resizing finishes, even if a new constraints event arrives during the work.
    processing = true;
    if (!globals.resizeAsync([this, weak = std::weak_ptr(lifetime), data = pixels, format = allocated, extent = limit,
                              orientation = transform] {
          if (weak.expired()) {
            return;
          }
          auto image = thumbnail(data.get(), format, extent, orientation);
          DeferredCall::callLater([this, weak, image = std::move(image)] mutable {
            if (weak.expired()) {
              return;
            }
            processing = false;
            schedule();
            onImage(std::move(image));
          });
        })) {
      fail();
    }
  }
};

WindowCapture::WindowCapture(
    WaylandConnection& wayland, std::string_view identifier, ImageExtent source, double sourceScale, ImageExtent limit,
    OnImage onImage
)
    : m_session(
          std::make_unique<Session>(
              wayland.extension<ImageCaptureGlobals>(), identifier, source, sourceScale, limit, std::move(onImage)
          )
      ) {
  m_session->globals.attach(*m_session);
}

WindowCapture::~WindowCapture() = default;
