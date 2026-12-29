#include "shell/wayland/wayland_toplevels.h"

#include "util/string_utils.h"
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

#include <algorithm>
#include <utility>

namespace {

  void
  managerToplevel(void* data, zwlr_foreign_toplevel_manager_v1* /*manager*/, zwlr_foreign_toplevel_handle_v1* handle) {
    static_cast<WaylandToplevels*>(data)->onToplevelCreated(handle);
  }

  void managerFinished(void* data, zwlr_foreign_toplevel_manager_v1* /*manager*/) {
    static_cast<WaylandToplevels*>(data)->onManagerFinished();
  }

  const zwlr_foreign_toplevel_manager_v1_listener kManagerListener = {
      .toplevel = managerToplevel,
      .finished = managerFinished,
  };

  void handleClosed(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    static_cast<WaylandToplevels*>(data)->onHandleClosed(handle);
  }

  void handleDone(void* data, zwlr_foreign_toplevel_handle_v1* handle) {
    static_cast<WaylandToplevels*>(data)->onHandleDone(handle);
  }

  void handleTitle(void* data, zwlr_foreign_toplevel_handle_v1* handle, const char* title) {
    static_cast<WaylandToplevels*>(data)->onHandleTitle(handle, title);
  }

  void handleAppId(void* data, zwlr_foreign_toplevel_handle_v1* handle, const char* appId) {
    static_cast<WaylandToplevels*>(data)->onHandleAppId(handle, appId);
  }

  void handleState(void* data, zwlr_foreign_toplevel_handle_v1* handle, wl_array* state) {
    static_cast<WaylandToplevels*>(data)->onHandleState(handle, state);
  }

  void handleOutputEnter(void* data, zwlr_foreign_toplevel_handle_v1* handle, wl_output* output) {
    static_cast<WaylandToplevels*>(data)->onHandleOutputEnter(handle, output);
  }
  void handleOutputLeave(void* data, zwlr_foreign_toplevel_handle_v1* handle, wl_output* output) {
    static_cast<WaylandToplevels*>(data)->onHandleOutputLeave(handle, output);
  }
  void handleParent(
      void* /*data*/, zwlr_foreign_toplevel_handle_v1* /*handle*/, zwlr_foreign_toplevel_handle_v1* /*parent*/
  ) {}

  const zwlr_foreign_toplevel_handle_v1_listener kHandleListener = {
      .title = handleTitle,
      .app_id = handleAppId,
      .output_enter = handleOutputEnter,
      .output_leave = handleOutputLeave,
      .state = handleState,
      .done = handleDone,
      .closed = handleClosed,
      .parent = handleParent,
  };

} // namespace

void WaylandToplevels::bind(zwlr_foreign_toplevel_manager_v1* manager) {
  m_manager = manager;
  zwlr_foreign_toplevel_manager_v1_add_listener(m_manager, &kManagerListener, this);
}

void WaylandToplevels::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

void WaylandToplevels::cleanup() {
  for (auto& [handle, _] : m_handles) {
    if (handle != nullptr) {
      zwlr_foreign_toplevel_handle_v1_destroy(handle);
    }
  }
  m_handles.clear();
  m_currentHandle = nullptr;

  if (m_manager != nullptr) {
    zwlr_foreign_toplevel_manager_v1_stop(m_manager);
    zwlr_foreign_toplevel_manager_v1_destroy(m_manager);
    m_manager = nullptr;
  }
}

std::optional<ActiveToplevel> WaylandToplevels::current() const {
  if (m_currentHandle == nullptr) {
    return std::nullopt;
  }
  const auto it = m_handles.find(m_currentHandle);
  if (it == m_handles.end()) {
    return std::nullopt;
  }
  const auto title = StringUtils::windowTitleSingleLine(it->second.title);
  return ActiveToplevel{
      .title = title,
      .appId = it->second.appId,
      .identifier = it->second.appId + ":" + title,
      .handle = m_currentHandle,
  };
}

void WaylandToplevels::onToplevelCreated(zwlr_foreign_toplevel_handle_v1* handle) {
  if (handle == nullptr) {
    return;
  }
  m_handles.try_emplace(handle);
  zwlr_foreign_toplevel_handle_v1_add_listener(handle, &kHandleListener, this);
}

void WaylandToplevels::onManagerFinished() {
  if (m_manager != nullptr) {
    zwlr_foreign_toplevel_manager_v1_destroy(m_manager);
    m_manager = nullptr;
  }
}

void WaylandToplevels::onHandleClosed(zwlr_foreign_toplevel_handle_v1* handle) {
  const auto before = current();

  if (handle != nullptr) {
    zwlr_foreign_toplevel_handle_v1_destroy(handle);
    m_handles.erase(handle);
  }
  if (m_currentHandle == handle) {
    m_currentHandle = nullptr;
    m_currentHandle = latestActivatedHandle();
  }

  const bool activeChanged = notifyIfChanged(before);
  if (!activeChanged && m_changeCallback) {
    m_changeCallback();
  }
}

void WaylandToplevels::onHandleDone(zwlr_foreign_toplevel_handle_v1* handle) {
  auto it = m_handles.find(handle);
  if (it == m_handles.end()) {
    return;
  }

  const auto before = current();
  const bool hadModelChanges = it->second.dirty;
  it->second.minimized = it->second.pendingMinimized;
  if (it->second.activated) {
    m_currentHandle = handle;
  } else if (m_currentHandle == handle) {
    m_currentHandle = latestActivatedHandle();
  }
  it->second.dirty = false;

  const bool activeChanged = notifyIfChanged(before);
  if (hadModelChanges && !activeChanged && m_changeCallback) {
    m_changeCallback();
  }
}

void WaylandToplevels::onHandleTitle(zwlr_foreign_toplevel_handle_v1* handle, const char* title) {
  auto it = m_handles.find(handle);
  if (it == m_handles.end()) {
    return;
  }
  it->second.title = title != nullptr ? title : "";
  it->second.dirty = true;
  it->second.generation = ++m_generation;
}

void WaylandToplevels::onHandleAppId(zwlr_foreign_toplevel_handle_v1* handle, const char* appId) {
  auto it = m_handles.find(handle);
  if (it == m_handles.end()) {
    return;
  }
  it->second.appId = appId != nullptr ? appId : "";
  it->second.dirty = true;
  it->second.generation = ++m_generation;
}

void WaylandToplevels::onHandleState(zwlr_foreign_toplevel_handle_v1* handle, wl_array* state) {
  auto it = m_handles.find(handle);
  if (it == m_handles.end()) {
    return;
  }

  bool activated = false;
  bool minimized = false;
  bool fullscreen = false;
  if (state != nullptr) {
    const auto* value = static_cast<const std::uint32_t*>(state->data);
    const auto count = state->size / sizeof(std::uint32_t);
    for (std::size_t i = 0; i < count; ++i) {
      if (value[i] == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED) {
        activated = true;
      } else if (value[i] == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED) {
        minimized = true;
      } else if (value[i] == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) {
        fullscreen = true;
      }
    }
  }
  if (activated) {
    for (auto& [otherHandle, otherState] : m_handles) {
      if (otherHandle == handle || !otherState.activated) {
        continue;
      }
      otherState.activated = false;
      otherState.dirty = true;
      otherState.generation = ++m_generation;
    }
  }

  it->second.activated = activated;
  it->second.pendingMinimized = minimized;
  it->second.fullscreen = fullscreen;
  it->second.dirty = true;
  it->second.generation = ++m_generation;
}

bool WaylandToplevels::anyFullscreen() const {
  return std::ranges::any_of(m_handles, [](const auto& entry) {
    return entry.second.fullscreen && !entry.second.minimized;
  });
}

void WaylandToplevels::setMinimizeTargets(wl_surface* surface, wl_output* output, MinimizeTargets targets) {
  for (const auto& [_, state] : m_handles) {
    if (state.output == output) {
      targets.countHandle(state.identity());
    }
  }
  for (auto& [handle, state] : m_handles) {
    const auto icon = state.output == output ? targets.iconFor(state.identity()) : InputRect{};

    // A window can appear on several bars. Keep one stable target until it
    // disappears, then promote the next visible bar without waiting for a redraw.
    auto& rectangles = state.rectangles;
    const auto previous = rectangles.empty() ? Rectangle{} : rectangles.front();
    const auto it = std::ranges::find(rectangles, surface, &Rectangle::surface);
    if (icon.width <= 0 || icon.height <= 0) {
      if (it == rectangles.end()) {
        continue;
      }
      rectangles.erase(it);
    } else if (it == rectangles.end()) {
      rectangles.push_back({surface, icon});
    } else {
      it->icon = icon;
    }
    const auto next = rectangles.empty() ? Rectangle{} : rectangles.front();
    if (previous != next) {
      const auto& box = next.icon;
      zwlr_foreign_toplevel_handle_v1_set_rectangle(
          handle, next.surface ? next.surface : surface, box.x, box.y, box.width, box.height
      );
    }
  }
}

wl_output* WaylandToplevels::currentOutput() const {
  if (m_currentHandle == nullptr) {
    return nullptr;
  }
  const auto it = m_handles.find(m_currentHandle);
  if (it == m_handles.end()) {
    return nullptr;
  }
  return it->second.output;
}

void WaylandToplevels::onHandleOutputEnter(zwlr_foreign_toplevel_handle_v1* handle, wl_output* output) {
  auto it = m_handles.find(handle);
  if (it != m_handles.end()) {
    if (!std::ranges::contains(it->second.activeOutputs, output)) {
      it->second.activeOutputs.push_back(output);
    }
    if (it->second.output != output) {
      it->second.output = output;
      it->second.dirty = true;
      it->second.generation = ++m_generation;
    }
  }
}

void WaylandToplevels::onHandleOutputLeave(zwlr_foreign_toplevel_handle_v1* handle, wl_output* output) {
  auto it = m_handles.find(handle);
  if (it != m_handles.end()) {
    const auto pos = std::ranges::find(it->second.activeOutputs, output);
    if (pos != it->second.activeOutputs.end()) {
      it->second.activeOutputs.erase(pos);
    }
    if (it->second.output == output) {
      it->second.output = it->second.activeOutputs.empty() ? nullptr : it->second.activeOutputs.back();
      it->second.dirty = true;
      it->second.generation = ++m_generation;
    }
  }
}

bool WaylandToplevels::notifyIfChanged(const std::optional<ActiveToplevel>& before) {
  const auto now = current();
  if (before.has_value() != now.has_value()) {
    if (m_changeCallback) {
      m_changeCallback();
    }
    return true;
  }
  if (!before.has_value() || !now.has_value()) {
    return false;
  }
  if (before->title != now->title
      || before->appId != now->appId
      || before->identifier != now->identifier
      || before->handle != now->handle) {
    if (m_changeCallback) {
      m_changeCallback();
    }
    return true;
  }
  return false;
}

zwlr_foreign_toplevel_handle_v1* WaylandToplevels::latestActivatedHandle() const {
  zwlr_foreign_toplevel_handle_v1* bestHandle = nullptr;
  std::uint64_t bestGeneration = 0;

  for (const auto& [handle, state] : m_handles) {
    if (!state.activated) {
      continue;
    }
    if (bestHandle == nullptr || state.generation > bestGeneration) {
      bestHandle = handle;
      bestGeneration = state.generation;
    }
  }

  return bestHandle;
}
