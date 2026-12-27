#pragma once

#include "wayland/surface.h"

#include <chrono>
#include <memory>
#include <string>

struct ext_session_lock_v1;
struct ext_session_lock_surface_v1;
struct WaylandOutput;
class Box;
class Image;
class Label;
class ScrollView;

namespace greeter {
  struct Clock;
  struct Pixels;
  struct Wallpaper;

  class LockSurface final : public Surface {
  public:
    LockSurface(WaylandConnection& connection, ext_session_lock_v1* lock, const WaylandOutput& output);
    ~LockSurface() override;
    bool initialize() override;
    void updateOutput(const WaylandOutput& output, const Wallpaper& wallpaper);
    void updateClock(const Clock& clock);
    void wake();
    void resumeIfStalled();
    ScrollView& card() const { return *m_card; }

  private:
    void layout();
    void render() override;
    void onFrameCallbackDone() override { m_frameStarted = {}; }
    std::chrono::steady_clock::time_point m_frameStarted;

    ext_session_lock_v1* m_lock;
    wl_output* m_output;
    ext_session_lock_surface_v1* m_role = nullptr;
    std::unique_ptr<Box> m_background;
    Image* m_image = nullptr;
    std::string m_imagePath;
    std::shared_ptr<const Pixels> m_pixels;
    bool m_backgroundChanged = false;
    ScrollView* m_card = nullptr;
    Label* m_time = nullptr;
    Label* m_date = nullptr;
  };
} // namespace greeter
