#pragma once

#include "core/timer_manager.h"

#include <cstdint>
#include <functional>

struct wl_callback;
struct wl_surface;

// Reports once the compositor has presented the next commit of a surface, or after a timeout.
class SurfaceClearWait {
public:
  SurfaceClearWait() = default;
  ~SurfaceClearWait();

  SurfaceClearWait(const SurfaceClearWait&) = delete;
  SurfaceClearWait& operator=(const SurfaceClearWait&) = delete;

  // Call before the commit to wait for. False when the compositor cannot report the frame; done is not called then.
  // A presented frame reports from the main loop, after cancel() too, so done has to check that it still applies.
  [[nodiscard]] bool start(wl_surface* surface, std::function<void()> done);
  void cancel();

private:
  static void handleFrame(void* data, wl_callback* callback, std::uint32_t time);

  Timer m_timeout;
  wl_callback* m_frame = nullptr;
  std::function<void()> m_done;
};
