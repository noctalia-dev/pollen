#include "app/session_saver.h"

#include "browser/places.h"

#include <algorithm>
#include <vector>

namespace {
  constexpr std::chrono::seconds kQuietPeriod{22};
  constexpr std::chrono::seconds kMaxDelay{60};
} // namespace

SessionSaver::SessionSaver(const luciole::TabWorkspace& model, luciole::PinService& store, Capture capture)
    : m_model(model), m_store(store), m_capture(std::move(capture)) {}

void SessionSaver::start(bool enabled) {
  m_enabled = enabled;
  if (!enabled) {
    m_store.saveWindows({});
    return;
  }
  luciole::StateStore state(luciole::StateStore::pathFromEnvironment());
  const bool loaded = state.load();
  if (loaded && !state.state().windows.empty()) {
    m_restore = state.state().windows.back();
  }
  // A failed read must not let a fallback Home window overwrite a recoverable session.
  m_preserve = !loaded || m_restore.has_value();
}

void SessionSaver::setEnabled(bool enabled, luciole::WindowId window) {
  if (std::exchange(m_enabled, enabled) == enabled) {
    return;
  }
  cancel();
  m_preserve = false;
  if (enabled) {
    // Supersede any pending clear from when restoration was disabled.
    save(window);
  } else {
    m_restore.reset();
    m_store.saveWindows({});
  }
}

void SessionSaver::restored() {
  // Consume only the in-memory copy so the disk snapshot survives crashes until replaced.
  m_preserve = false;
  m_restore.reset();
}

void SessionSaver::changed(luciole::WindowId window) {
  if (m_held || !m_enabled || (m_preserve && !m_model.windows().at(window).active)) {
    return;
  }
  if (m_preserve) {
    m_preserve = false;
    m_restore.reset();
  }
  using namespace std::chrono_literals;
  const auto now = std::chrono::steady_clock::now();
  if (!m_dirty) {
    m_deadline = now + kMaxDelay;
  }
  m_dirty = window;
  const auto due = std::min(now + kQuietPeriod, m_deadline);
  const auto delay = std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(due - now));
  m_timer.start(delay, [this] { save(std::exchange(m_dirty, 0)); });
}

void SessionSaver::windowClosed(luciole::WindowId window, luciole::WindowId surviving) {
  if (!m_enabled || m_preserve) {
    return;
  }
  m_restore = m_capture(window);
  cancel();
  save(surviving);
}

void SessionSaver::finish(luciole::WindowId window) {
  cancel();
  if (!window || m_preserve) {
    return;
  }
  if (!m_enabled || !m_model.windows().at(window).active) {
    m_restore.reset();
    m_store.saveWindows({});
  } else {
    save(window);
  }
}

void SessionSaver::save(luciole::WindowId window) {
  if (auto saved = m_capture(window)) {
    std::vector<luciole::SavedWindow> windows;
    windows.push_back(std::move(*saved));
    m_store.saveWindows(std::move(windows));
  }
}

void SessionSaver::cancel() {
  m_timer.stop();
  m_dirty = 0;
}
