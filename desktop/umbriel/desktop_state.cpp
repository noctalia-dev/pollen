#include "umbriel/desktop_state.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "shell/wayland/foreign_toplevels.h"
#include "umbriel-ipc/client.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <tuple>

namespace umbriel {
  namespace {
    namespace ipc = pollen::umbriel::ipc;
    using nlohmann::json;
    constexpr Logger kLog("desktop_state");

    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::milliseconds(500); }

    bool action(json request) {
      const auto result = ipc::action(ipc::socketPath(), std::move(request), deadline());
      if (!result) {
        kLog.warn("Umbriel action failed: {}", result.error());
      }
      return result.has_value();
    }

    const json& field(const json& entry, std::string_view key) {
      static const json missing(json::value_t::discarded);
      const auto it = entry.find(key);
      return it == entry.end() ? missing : *it;
    }

    std::string jsonString(const json& entry, std::string_view key) {
      const auto& value = field(entry, key);
      return value.is_string() ? value.get<std::string>() : std::string{};
    }

    std::int32_t coordinate(const json& entry, std::string_view key) {
      const auto& value = field(entry, key);
      return value.is_number_integer() ? value.get<std::int32_t>() : 0;
    }

    std::optional<KeyboardLayoutState> parseLayout(const json& data) {
      const auto& names = field(data, "names");
      const auto& index = field(data, "current_index");
      if (!names.is_array()
          || !index.is_number_integer()
          || index.get<std::uint64_t>() >= names.size()
          || index.get<std::uint64_t>() > std::numeric_limits<int>::max()) {
        return std::nullopt;
      }
      KeyboardLayoutState state;
      state.currentIndex = index.get<int>();
      state.names.reserve(names.size());
      for (const auto& name : names) {
        if (!name.is_string()) {
          return std::nullopt;
        }
        state.names.push_back(name.get<std::string>());
      }
      return state;
    }

    std::optional<WindowMinimizeState> parseMinimizeState(const json& entry) {
      const auto& minimized = field(entry, "minimized");
      const auto& minimizable = field(entry, "minimizable");
      if (!minimized.is_boolean() || !minimizable.is_boolean()) {
        kLog.warn("windows snapshot requires boolean minimized and minimizable fields");
        return std::nullopt;
      }
      return WindowMinimizeState{.minimized = minimized.get<bool>(), .minimizable = minimizable.get<bool>()};
    }
  } // namespace

  DesktopState::DesktopState(WaylandConnection& wayland)
      : m_wayland(wayland), m_toplevels(wayland.extension<ForeignToplevels>()) {}

  DesktopState::~DesktopState() { m_toplevels.setChangeCallback({}); }

  void DesktopState::setToplevelChangeCallback(ChangeCallback callback) {
    m_toplevelChangeCallback = std::move(callback);
    m_toplevels.setChangeCallback([this] { notifyToplevelsChanged(); });
  }

  void DesktopState::notifyToplevelsChanged() {
    if (m_toplevelNotifyPending || !m_toplevelChangeCallback) {
      return;
    }
    m_toplevelNotifyPending = true;
    std::weak_ptr<int> weak = m_lifetime;
    DeferredCall::callLater([this, weak] {
      if (weak.expired()) {
        return;
      }
      m_toplevelNotifyPending = false;
      if (m_toplevelChangeCallback) {
        m_toplevelChangeCallback();
      }
    });
  }

  void DesktopState::reset() {
    const bool overviewWasOpen = isOverviewOpen();
    const bool hadLayout = m_keyboardLayout.has_value();
    m_workspaces.clear();
    m_focusedOutput.clear();
    m_windows.clear();
    m_focusedWindowId.reset();
    m_overviewOpen.reset();
    m_keyboardLayout.reset();
    if (m_workspaceChangeCallback) {
      m_workspaceChangeCallback();
    }
    notifyToplevelsChanged();
    if (overviewWasOpen && m_overviewChangeCallback) {
      m_overviewChangeCallback();
    }
    if (hadLayout && m_keyboardChangeCallback) {
      m_keyboardChangeCallback();
    }
  }

  void DesktopState::handleEvent(std::string_view event, const json& data) {
    if (event == "workspaces") {
      updateWorkspaces(data);
    } else if (event == "windows") {
      updateWindows(data);
    } else if (event == "keyboard_layout") {
      auto layout = parseLayout(data);
      if (!layout && !data.is_null()) {
        kLog.warn("invalid keyboard_layout snapshot");
      }
      if (layout != m_keyboardLayout) {
        m_keyboardLayout = std::move(layout);
        if (m_keyboardChangeCallback) {
          m_keyboardChangeCallback();
        }
      }
    } else if (event == "overview") {
      // The switcher owns its keyboard grab and must not reveal auto-hidden shell surfaces.
      const bool open = field(data, "open") == true && !(field(data, "mode") == "switcher");
      if (m_overviewOpen != open) {
        m_overviewOpen = open;
        if (m_overviewChangeCallback) {
          m_overviewChangeCallback();
        }
      }
    }
  }

  void DesktopState::updateWorkspaces(const json& data) {
    if (!data.is_array()) {
      kLog.warn("workspaces snapshot must be an array");
      return;
    }
    decltype(m_workspaces) next;
    std::string focused;
    for (const auto& entry : data) {
      const auto& output = field(entry, "output");
      const auto& index = field(entry, "index");
      if (output.is_null() && index.is_null()) {
        continue;
      }
      Workspace workspace;
      workspace.id = jsonString(entry, "id");
      if (!output.is_string()
          || output == ""
          || !index.is_number_integer()
          || index == 0
          || index.get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max()
          || workspace.id.empty()
          || !field(entry, "name").is_string()
          || !field(entry, "active").is_boolean()
          || !field(entry, "urgent").is_boolean()
          || !field(entry, "occupied").is_boolean()
          || !field(entry, "focused").is_boolean()) {
        kLog.warn("invalid workspace in workspaces snapshot");
        return;
      }
      workspace.name = entry.at("name").get<std::string>();
      workspace.index = index.get<std::uint32_t>();
      workspace.active = entry.at("active").get<bool>();
      workspace.urgent = entry.at("urgent").get<bool>();
      workspace.occupied = entry.at("occupied").get<bool>();
      workspace.focused = entry.at("focused").get<bool>();
      const auto& connector = output.get_ref<const std::string&>();
      if (workspace.focused) {
        focused = connector;
      }
      next[connector].push_back(std::move(workspace));
    }
    for (auto& [connector, list] : next) {
      std::ranges::sort(list, {}, &Workspace::index);
    }
    if (next != m_workspaces) {
      m_workspaces = std::move(next);
      m_focusedOutput = std::move(focused);
      if (m_workspaceChangeCallback) {
        m_workspaceChangeCallback();
      }
    }
  }

  void DesktopState::updateWindows(const json& data) {
    if (!data.is_array()) {
      kLog.warn("windows snapshot must be an array");
      bool changed = false;
      for (auto& entry : m_windows) {
        changed |= entry.window.minimizeState.has_value();
        entry.window.minimizeState.reset();
      }
      if (changed) {
        notifyToplevelsChanged();
      }
      return;
    }
    std::vector<WindowEntry> next;
    next.reserve(data.size());
    std::optional<std::string> focused;
    for (const auto& entry : data) {
      auto id = jsonString(entry, "id");
      if (id.empty()) {
        continue;
      }
      auto& row = next.emplace_back();
      row.output = jsonString(entry, "output");
      row.scratchpad = jsonString(entry, "scratchpad");
      row.visible = field(entry, "visible") == true;
      auto& window = row.window;
      window.windowId = std::move(id);
      window.workspaceId = jsonString(entry, "workspace");
      window.appId = jsonString(entry, "app_id");
      window.title = jsonString(entry, "title");
      window.x = coordinate(entry, "x");
      // Every tab of a group reports the group's box, so its place among the tabs breaks the tie.
      const auto tab = std::max(coordinate(entry, "tab_index"), 0);
      window.y = std::min(coordinate(entry, "y"), std::numeric_limits<std::int32_t>::max() - tab) + tab;
      window.minimizeState = parseMinimizeState(entry);
      if (!focused && field(entry, "active") == true) {
        focused = window.windowId;
      }
    }
    if (next == m_windows && focused == m_focusedWindowId) {
      return;
    }
    const bool workspaceChanged =
        focused != m_focusedWindowId || !std::ranges::equal(next, m_windows, [](const auto& a, const auto& b) {
          return a.window.windowId == b.window.windowId
              && a.window.workspaceId == b.window.workspaceId
              && a.output == b.output
              && a.window.appId == b.window.appId
              && a.window.title == b.window.title;
        });
    m_focusedWindowId = std::move(focused);
    m_windows = std::move(next);
    if (workspaceChanged && m_workspaceChangeCallback) {
      m_workspaceChangeCallback();
    }
    notifyToplevelsChanged();
  }

  wl_output* DesktopState::preferredInteractiveOutput() const {
    const auto* info = preferredInteractiveOutputInfo();
    return info ? info->output : nullptr;
  }

  const WaylandOutput* DesktopState::preferredInteractiveOutputInfo() const {
    const auto& outputs = m_wayland.outputs();
    if (!m_focusedOutput.empty()) {
      for (const auto& output : outputs) {
        if (output.connectorName == m_focusedOutput && output.output != nullptr) {
          return &output;
        }
      }
    }
    if (auto* surface = m_wayland.lastKeyboardSurface()) {
      if (const auto* output = outputs.find(m_wayland.outputForSurface(surface))) {
        return output;
      }
    }
    return outputs.empty() ? nullptr : &outputs.front();
  }

  const std::vector<Workspace>& DesktopState::workspaces(wl_output* output) const {
    static const std::vector<Workspace> empty;
    const auto* info = m_wayland.outputs().find(output);
    if (!info) {
      return empty;
    }
    const auto it = m_workspaces.find(info->connectorName);
    return it == m_workspaces.end() ? empty : it->second;
  }

  bool DesktopState::activateWorkspace(wl_output* output, const Workspace& workspace) const {
    const auto* info = m_wayland.outputs().find(output);
    if (!info || info->connectorName.empty() || workspace.id.empty()) {
      return false;
    }
    const auto result = ipc::activateWorkspace(ipc::socketPath(), workspace.id, info->connectorName, deadline());
    if (!result) {
      kLog.warn("could not activate workspace '{}': {}", workspace.id, result.error());
    }
    return result.has_value();
  }

  bool DesktopState::hasVisibleScratchpad(wl_output* output) const {
    const auto* info = m_wayland.outputs().find(output);
    return std::ranges::any_of(m_windows, [&](const WindowEntry& row) {
      return row.visible
          && !row.scratchpad.empty()
          && (!output || (info && !info->connectorName.empty() && row.output == info->connectorName));
    });
  }

  std::vector<Window> DesktopState::windows(wl_output* output) const {
    const auto* info = m_wayland.outputs().find(output);
    if (output && (!info || info->connectorName.empty())) {
      return {};
    }
    std::vector<Window> result;
    result.reserve(m_windows.size());
    for (const auto& row : m_windows) {
      if (row.window.workspaceId.empty() || (output && row.output != info->connectorName)) {
        continue;
      }
      auto& window = result.emplace_back(row.window);
      std::tie(window.iconName, window.iconPixels) = m_toplevels.iconForIdentifier(window.windowId);
    }
    return result;
  }

  bool DesktopState::focusWindow(const std::string& windowId, bool warpPointer) const {
    return !windowId.empty()
        && action({{"action", warpPointer ? "window-focus-warp" : "window-focus"}, {"window", windowId}});
  }

  bool DesktopState::canMinimize(const std::string& windowId) const {
    for (const auto& row : m_windows) {
      if (row.window.windowId == windowId) {
        const auto& state = row.window.minimizeState;
        return state && state->minimizable && !state->minimized;
      }
    }
    return false;
  }

  void DesktopState::focusOrMinimizeWindow(const std::string& windowId) const {
    if (m_focusedWindowId == windowId && canMinimize(windowId)) {
      action({{"action", "window-minimize"}, {"window", windowId}});
    } else {
      focusWindow(windowId);
    }
  }

  void DesktopState::minimizeWindow(const std::string& windowId) const {
    if (canMinimize(windowId)) {
      action({{"action", "window-minimize"}, {"window", windowId}});
    }
  }

  void DesktopState::closeWindow(const std::string& windowId) const {
    if (!windowId.empty()) {
      action({{"action", "window-close"}, {"window", windowId}});
    }
  }

  bool DesktopState::cycleKeyboardLayout() const { return action({{"action", "keyboard-layout-next"}}); }
  bool DesktopState::closeOverview() const { return action({{"action", "overview-close"}}); }
  bool DesktopState::requestSessionExit() const {
    // Pollen's session menu already owns confirmation.
    return action({{"action", "session-quit"}, {"skip_confirmation", true}});
  }
  bool DesktopState::setOutputPower(bool on) const { return action({{"action", on ? "dpms-on" : "dpms-off"}}); }
} // namespace umbriel
