#include "theme/login_sync.h"

#include "config/config_service.h"
#include "core/log.h"
#include "shell/wallpaper/wallpaper_ipc.h"
#include "theme/theme_service.h"
#include "wayland/wayland_connection.h"

namespace pollen::desktop::theme {
  void LoginSync::schedule() {
    // Coalesce output changes and the palette resolved after a wallpaper change.
    m_timer.start(std::chrono::milliseconds(400), [this] { publish(); });
  }

  void LoginSync::publish() {
    if (m_busy) {
      schedule();
      return;
    }
    const auto& shell = m_config.config().shell;
    login::Source source{
        .light = m_theme.isLightMode(),
        .family = m_config.fontFamilies().regular,
        .size = shell.font.size,
        .panel = wallpaper::lockPanel(m_config),
        .rounding = shell.cornerRadiusScale,
        .time = shell.timeFormat,
        .date = shell.dateFormat,
        .colors = m_theme.resolvedColors(),
        .wallpapers = wallpaper::backgrounds(m_config, m_wayland.outputs())
    };
    if (source == m_previous) {
      return;
    }
    m_previous = source;
    m_busy = true;
    m_worker = std::jthread([this, source = std::move(source)](const std::stop_token& stop) {
      g_autoptr(GCancellable) cancel = g_cancellable_new();
      std::stop_callback interrupt(stop, [cancel] { g_cancellable_cancel(cancel); });
      // Check before decoding any images. The service rechecks ownership at publication.
      if (login::request(login::status, nullptr, cancel) == login::State::Mine
          && login::request(login::update, &source, cancel) != login::State::Mine
          && !stop.stop_requested()) {
        Logger("login").warn("Could not update the shared login appearance");
      }
      m_busy = false;
    });
  }
} // namespace pollen::desktop::theme
