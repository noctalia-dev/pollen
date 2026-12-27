#pragma once

#include "browser/tab_workspace.h"
#include "config/state_store.h"
#include "core/timer_manager.h"

#include <chrono>
#include <functional>
#include <optional>
#include <utility>

namespace luciole {
  class PinService;
}

// Remembers the last browser window's tabs and hands them back once, for "restore last window". The saved copy on disk
// stays until the user changes a window, so a crash or an unread file cannot lose it.
class SessionSaver {
public:
  using Capture = std::function<std::optional<luciole::SavedWindow>(luciole::WindowId)>;
  SessionSaver(const luciole::TabWorkspace& model, luciole::PinService& store, Capture capture);

  // Reads the saved window, or forgets it when restoring is off.
  void start(bool enabled);
  // Settings changed; `window` is the window to save from now on.
  void setEnabled(bool enabled, luciole::WindowId window);
  // The window to restore, until restored() consumes it.
  const luciole::SavedWindow* restorable() const { return m_enabled && m_restore ? &*m_restore : nullptr; }
  void restored();
  // Saves `window` after a quiet period.
  void changed(luciole::WindowId window);
  // `window` closes while `surviving` stays open: a new window can restore it.
  void windowClosed(luciole::WindowId window, luciole::WindowId surviving);
  // Saves at once: `window` is the last one, or 0.
  void finish(luciole::WindowId window);

  // Ignores the changes of filling a window while an unrestored one is still saved.
  class Hold {
  public:
    explicit Hold(SessionSaver& saver) : m_saver(saver), m_previous(std::exchange(saver.m_held, saver.m_preserve)) {}
    ~Hold() { m_saver.m_held = m_previous; }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

  private:
    SessionSaver& m_saver;
    bool m_previous;
  };

private:
  void save(luciole::WindowId window);
  void cancel();

  const luciole::TabWorkspace& m_model;
  luciole::PinService& m_store;
  Capture m_capture;
  bool m_enabled = false;
  // Unconsumed startup or last-closed window; m_preserve keeps the disk copy until the user changes a window.
  std::optional<luciole::SavedWindow> m_restore;
  bool m_preserve = false;
  bool m_held = false;
  Timer m_timer;
  std::chrono::steady_clock::time_point m_deadline;
  luciole::WindowId m_dirty = 0;
};
