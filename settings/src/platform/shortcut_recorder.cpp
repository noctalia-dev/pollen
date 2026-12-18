#include "platform/shortcut_recorder.h"

#include "i18n/i18n.h"
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "platform/shortcut_inhibit.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"

#include <chrono>

namespace pollen {
  ShortcutRecorder::ShortcutRecorder(ShortcutRecorderHost host) : m_host(std::move(host)) {}

  ShortcutRecorder::~ShortcutRecorder() { stop(); }

  void ShortcutRecorder::sync() {
    // Only the active chord recorder captures all keys. Leave text fields uninhibited.
    if (m_finishing
        || !m_host.recordingChord()
        || m_session
        || m_host.wayland.lastKeyboardSurface() != m_host.surface.wlSurface()) {
      return;
    }
    m_session = true;
    m_inhibitor =
        m_host.wayland.extension<ShortcutInhibitManager>().inhibit(m_host.surface.wlSurface(), m_host.wayland.seat());
    if (!m_inhibitor) {
      m_host.feedback(i18n::tr("settings.bindings.reserved"), Notice::Warning);
      return;
    }
    static const zwp_keyboard_shortcuts_inhibitor_v1_listener listener{
        .active =
            [](void* data, zwp_keyboard_shortcuts_inhibitor_v1*) {
              auto& self = *static_cast<ShortcutRecorder*>(data);
              if (!self.m_finishing) {
                self.m_timer.stop();
              }
            },
        .inactive = [](void* data,
                       zwp_keyboard_shortcuts_inhibitor_v1*) { static_cast<ShortcutRecorder*>(data)->unavailable(); }
    };
    zwp_keyboard_shortcuts_inhibitor_v1_add_listener(m_inhibitor, &listener, this);
    // Some compositors can decline the request (e.g. via a window rule)
    // without an initial inactive event. Don't wait indefinitely.
    m_timer.start(std::chrono::seconds(1), [this] { unavailable(); });
  }

  void ShortcutRecorder::stop() {
    m_timer.stop();
    if (m_inhibitor) {
      zwp_keyboard_shortcuts_inhibitor_v1_destroy(m_inhibitor);
      m_inhibitor = nullptr;
    }
    m_session = false;
    m_finishing = false;
    m_recordedKeys.clear();
  }

  void ShortcutRecorder::finish() {
    // The recorder commits on key-down. Keep the inhibitor until key-up and
    // modifier release, so a Super tap or release binding cannot fire.
    if (!m_inhibitor || (m_recordedKeys.empty() && m_host.wayland.keyboardModifiers() == 0)) {
      stop();
    } else if (!m_finishing) {
      m_finishing = true;
      m_host.wayland.stopKeyRepeat();
      // Bound the release wait if a keyboard is disconnected mid-chord.
      m_timer.start(std::chrono::seconds(3), [this] { stop(); });
    }
  }

  void ShortcutRecorder::unavailable() {
    if (m_host.recordingChord()) {
      m_host.clearFocus();
      m_host.feedback(i18n::tr("settings.bindings.capture-unavailable"), Notice::Error);
    }
    stop();
  }
} // namespace pollen
