#pragma once

#include "capture/pointer_cursor_capture.h"
#include "capture/screenshot_image.h"
#include "core/timer_manager.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ScreenshotCapture {
public:
  using CompletionCallback = std::function<void(std::optional<capture::ScreenshotImage>, std::string error)>;

  explicit ScreenshotCapture(WaylandConnection& wayland);
  ~ScreenshotCapture();

  bool available() const noexcept;
  bool busy() const noexcept { return m_busy; }

  void capture(
      wl_output* output, std::optional<LogicalRect> region, bool showCursor, bool retainCursor,
      CompletionCallback onComplete
  );
  void cancelInFlight();

private:
  void captureBackground();
  void finish(std::optional<ScreencopyImage> image, std::string error);

  WaylandConnection& m_wayland;
  ScreencopyCapture m_backgroundCapture;
  PointerCursorCapture m_cursorCapture;
  Timer m_timeout;
  wl_output* m_output = nullptr;
  std::optional<LogicalRect> m_region;
  std::optional<capture::CapturedCursor> m_cursor;
  capture::CursorToggleStatus m_cursorStatus = capture::CursorToggleStatus::NotCaptured;
  bool m_busy = false;
  bool m_showCursor = false;
  CompletionCallback m_onComplete;
};

// Captures several outputs at once: every request is submitted before any reply, and `done` runs once with
// the frames in their original order, outside the last Wayland callback. Destroying the batch cancels it.
class ScreenshotCaptureBatch {
public:
  struct Frame {
    wl_output* output = nullptr;
    std::optional<LogicalRect> region;
    std::optional<capture::ScreenshotImage> image;
    std::string error;
  };
  using DoneCallback = std::function<void(std::vector<Frame> frames)>;

  ScreenshotCaptureBatch(
      WaylandConnection& wayland, std::vector<Frame> frames, bool showCursor, bool retainCursor, DoneCallback done
  );

  // Whole-output frames for `outputs`.
  [[nodiscard]] static std::vector<Frame> framesFor(const std::vector<wl_output*>& outputs);

private:
  std::vector<Frame> m_frames;
  std::vector<std::unique_ptr<ScreenshotCapture>> m_requests;
  std::size_t m_remaining = 0;
  DoneCallback m_done;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
