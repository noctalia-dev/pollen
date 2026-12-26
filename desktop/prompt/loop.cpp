#include "prompt/loop.h"

#include "core/deferred_call.h"
#include "core/timer_manager.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"

#include <cerrno>
#include <cstring>
#include <glib.h>
#include <stdexcept>
#include <vector>
#include <wayland-client.h>

namespace pollen::desktop::prompt {
  void run(WaylandConnection& connection, const std::function<bool()>& keepRunning) {
    auto* display = connection.display();
    auto* context = g_main_context_default();
    g_autoptr(GMainContextPusher) owner = g_main_context_pusher_new(context);
    std::vector<GPollFD> fds(8);
    while (wl_display_dispatch_pending(display) >= 0) {
      DeferredCall::drainWakeFd();
      for (auto& task : DeferredCall::takePending()) {
        task();
      }
      TimerManager::instance().tick();
      connection.repeatTick();
      if (!keepRunning()) {
        return;
      }
      Surface::drainPendingFrameWork();
      Surface::drainPendingRenders();

      int priority = 0, timeout = -1;
      g_main_context_prepare(context, &priority);
      int count = 0;
      // Registration, request cancellation and authentication all dispatch on this context.
      while (
          (count = g_main_context_query(context, priority, &timeout, fds.data() + 2, static_cast<int>(fds.size() - 2)))
          > static_cast<int>(fds.size() - 2)) {
        fds.resize(static_cast<std::size_t>(count) + 2);
      }
      for (int delay : {TimerManager::instance().pollTimeoutMs(), connection.repeatPollTimeoutMs()}) {
        if (delay >= 0 && (timeout < 0 || delay < timeout)) {
          timeout = delay;
        }
      }
      if (Surface::hasPendingFrameWork() || Surface::hasPendingRenders()) {
        timeout = 0;
      }
      fds[0] = {wl_display_get_fd(display), G_IO_IN, 0};
      fds[1] = {DeferredCall::wakeFd(), G_IO_IN, 0};
      // EGL can queue Wayland events during rendering. Dispatch them before blocking.
      if (wl_display_prepare_read(display) != 0) {
        continue;
      }
      if (wl_display_flush(display) < 0) {
        if (errno != EAGAIN) {
          wl_display_cancel_read(display);
          return;
        }
        fds[0].events |= G_IO_OUT;
      }
      if (g_poll(fds.data(), static_cast<guint>(count) + 2, timeout) < 0) {
        const int error = errno;
        wl_display_cancel_read(display);
        if (error == EINTR) {
          continue;
        }
        throw std::runtime_error(std::strerror(error));
      }
      if (fds[0].revents & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
        wl_display_cancel_read(display);
        return;
      }
      if (fds[0].revents & G_IO_IN) {
        if (wl_display_read_events(display) < 0) {
          return;
        }
      } else {
        wl_display_cancel_read(display);
      }
      if (g_main_context_check(context, priority, fds.data() + 2, count)) {
        g_main_context_dispatch(context);
      }
    }
  }
} // namespace pollen::desktop::prompt
