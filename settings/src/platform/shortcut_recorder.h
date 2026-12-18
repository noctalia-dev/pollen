#pragma once

#include "app/notice.h"
#include "core/timer_manager.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>

struct zwp_keyboard_shortcuts_inhibitor_v1;
class ToplevelSurface;
class WaylandConnection;

namespace pollen {
  struct ShortcutRecorderHost {
    WaylandConnection& wayland;
    ToplevelSurface& surface;
    std::function<bool()> recordingChord;
    std::function<void()> clearFocus;
    std::function<void(const std::string&, Notice)> feedback;
  };

  class ShortcutRecorder {
  public:
    explicit ShortcutRecorder(ShortcutRecorderHost host);
    ~ShortcutRecorder();

    bool finishing() const { return m_finishing; }

    bool hasSession() const { return m_session; }

    void sync();
    void stop();
    void finish();

    void keyPressed(std::uint32_t key) { m_recordedKeys.insert(key); }

    void keyReleased(std::uint32_t key) { m_recordedKeys.erase(key); }

  private:
    void unavailable();

    ShortcutRecorderHost m_host;
    zwp_keyboard_shortcuts_inhibitor_v1* m_inhibitor = nullptr;
    bool m_session = false;
    bool m_finishing = false;
    std::set<std::uint32_t> m_recordedKeys;
    Timer m_timer;
  };
} // namespace pollen
