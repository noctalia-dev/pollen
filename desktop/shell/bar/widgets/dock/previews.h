#pragma once

#include "core/timer_manager.h"

#include <cstddef>
#include <memory>
#include <optional>

class ConfigService;
struct DockWidgetOptions;
class InputArea;
class WaylandConnection;
class Widget;
struct PointerEvent;
struct wl_output;

namespace shell::dock {
  class Actions;
  struct DockModel;

  class Previews {
  public:
    Previews(
        WaylandConnection& wayland, wl_output* host, Widget& widget, const DockModel& model, Actions& actions,
        const DockWidgetOptions& options, ConfigService& config
    );
    ~Previews();

    void enter(std::size_t tile, InputArea& area);
    void leave(std::size_t tile);
    void dismiss();
    void refresh();
    bool onPointerEvent(const PointerEvent& event);

  private:
    struct Popup;
    void show(std::size_t tile, InputArea& area);
    void scheduleHide();
    WaylandConnection& m_wayland;
    wl_output* m_host;
    Widget& m_widget;
    const DockModel& m_model;
    Actions& m_actions;
    const DockWidgetOptions& m_options;
    ConfigService& m_config;
    Timer m_show;
    Timer m_hide;
    std::optional<std::size_t> m_hover;
    std::unique_ptr<Popup> m_popup;
  };
} // namespace shell::dock
