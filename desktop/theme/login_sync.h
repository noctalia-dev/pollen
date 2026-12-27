#pragma once

#include "core/timer_manager.h"
#include "pollen-desktop-ipc/login.h"

#include <atomic>
#include <optional>
#include <thread>

class ConfigService;
class WaylandConnection;

namespace pollen::desktop::theme {
  class ThemeService;

  class LoginSync {
  public:
    LoginSync(const ConfigService& config, const ThemeService& theme, const WaylandConnection& wayland)
        : m_config(config), m_theme(theme), m_wayland(wayland) {}
    void schedule();

  private:
    void publish();
    const ConfigService& m_config;
    const ThemeService& m_theme;
    const WaylandConnection& m_wayland;
    Timer m_timer;
    std::optional<login::Source> m_previous;
    std::atomic_bool m_busy = false;
    std::jthread m_worker;
  };
} // namespace pollen::desktop::theme
