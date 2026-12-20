#pragma once

#include "core/timer_manager.h"
#include "render/core/rgba_image.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

class ImageCaptureGlobals;
class WaylandConnection;
struct WindowThumbnailCapturePending;
struct ext_foreign_toplevel_handle_v1;

// One-shot snapshots from an ext-foreign-toplevel handle: positive bounds downscale; zero bounds keep native size.
class WindowThumbnailCapture {
public:
  using CompletionCallback = std::function<void(std::optional<RgbaImage>, std::string error)>;

  explicit WindowThumbnailCapture(WaylandConnection& wayland);
  ~WindowThumbnailCapture();

  bool available() const noexcept;
  bool busy() const noexcept { return m_pending != nullptr; }
  void capture(ext_foreign_toplevel_handle_v1* handle, int maxWidth, int maxHeight, CompletionCallback onComplete);
  void cancelInFlight();

private:
  friend struct WindowThumbnailCapturePending;
  void fail(std::string message);
  void finish(RgbaImage image);

  WaylandConnection& m_wayland;
  ImageCaptureGlobals& m_imageCapture;
  std::unique_ptr<WindowThumbnailCapturePending> m_pending;
  CompletionCallback m_onComplete;
  Timer m_timeout;
};
