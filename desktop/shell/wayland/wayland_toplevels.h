#pragma once

#include "icons/app_icon.h"
#include "shell/wayland/minimize_target.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct zwlr_foreign_toplevel_handle_v1;
struct zwlr_foreign_toplevel_manager_v1;
struct wl_array;
struct wl_output;

struct ToplevelIcon {
  std::string name;
  std::shared_ptr<const ToplevelIconPixels> pixels;

  bool operator==(const ToplevelIcon&) const = default;
};

struct ActiveToplevel {
  std::string title;
  std::string appId;
  std::string identifier;
  zwlr_foreign_toplevel_handle_v1* handle = nullptr;
  ToplevelIcon icon;
};

class WaylandToplevels {
public:
  using ChangeCallback = std::function<void()>;

  void bind(zwlr_foreign_toplevel_manager_v1* manager);
  void setChangeCallback(ChangeCallback callback);
  void cleanup();

  std::optional<ActiveToplevel> current() const;
  wl_output* currentOutput() const;
  bool anyFullscreen() const;
  void setMinimizeTargets(wl_surface* surface, wl_output* output, MinimizeTargets targets);

  // Listener entrypoints called by C callbacks
  void onToplevelCreated(zwlr_foreign_toplevel_handle_v1* handle);
  void onManagerFinished();
  void onHandleClosed(zwlr_foreign_toplevel_handle_v1* handle);
  void onHandleDone(zwlr_foreign_toplevel_handle_v1* handle);
  void onHandleTitle(zwlr_foreign_toplevel_handle_v1* handle, const char* title);
  void onHandleAppId(zwlr_foreign_toplevel_handle_v1* handle, const char* appId);
  void onHandleState(zwlr_foreign_toplevel_handle_v1* handle, wl_array* state);
  void onHandleOutputEnter(zwlr_foreign_toplevel_handle_v1* handle, wl_output* output);
  void onHandleOutputLeave(zwlr_foreign_toplevel_handle_v1* handle, wl_output* output);

private:
  struct Rectangle {
    wl_surface* surface = nullptr;
    InputRect icon;
    bool operator==(const Rectangle&) const = default;
  };

  struct ToplevelState {
    std::string title;
    std::string appId;
    wl_output* output = nullptr;
    std::vector<wl_output*> activeOutputs;
    bool activated = false;
    bool minimized = false;
    bool pendingMinimized = false;
    bool fullscreen = false;
    bool dirty = false;
    std::uint64_t generation = 0;
    std::vector<Rectangle> rectangles;

    ToplevelIdentity identity() const { return {appId, title, activated, minimized}; }
  };

  bool notifyIfChanged(const std::optional<ActiveToplevel>& before);
  zwlr_foreign_toplevel_handle_v1* latestActivatedHandle() const;

  zwlr_foreign_toplevel_manager_v1* m_manager = nullptr;
  std::unordered_map<zwlr_foreign_toplevel_handle_v1*, ToplevelState> m_handles;
  zwlr_foreign_toplevel_handle_v1* m_currentHandle = nullptr;
  std::uint64_t m_generation = 0;
  ChangeCallback m_changeCallback;
};
