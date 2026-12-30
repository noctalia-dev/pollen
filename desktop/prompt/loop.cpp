#include "prompt/loop.h"

#include "core/deferred_call.h"
#include "core/glib_poll_source.h"
#include "core/poll_source.h"
#include "core/timer_manager.h"
#include "umbriel-ipc/event_connection.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"

#include <cerrno>
#include <cstring>
#include <poll.h>
#include <stdexcept>
#include <vector>
#include <wayland-client.h>

namespace pollen::desktop::prompt {
  void
  run(WaylandConnection& connection, const std::function<bool()>& keepRunning, umbriel::ipc::EventConnection* events,
      PollSource* extra) {
    auto* display = connection.display();
    GlibPollSource glib;
    std::vector<pollfd> fds;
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

      fds.clear();
      fds.push_back({wl_display_get_fd(display), POLLIN, 0});
      fds.push_back({DeferredCall::wakeFd(), POLLIN, 0});
      if (events) {
        fds.push_back({events->fd(), POLLIN, 0});
      }
      const auto extraStart = extra ? extra->addPollFds(fds) : 0;
      // Registration, request cancellation and authentication all dispatch on the default context.
      const auto glibStart = glib.addPollFds(fds);
      int timeout = glib.pollTimeoutMs();
      for (int delay :
           {TimerManager::instance().pollTimeoutMs(), connection.repeatPollTimeoutMs(),
            events ? events->pollTimeoutMs() : -1, extra ? extra->pollTimeoutMs() : -1}) {
        if (delay >= 0 && (timeout < 0 || delay < timeout)) {
          timeout = delay;
        }
      }
      if (Surface::hasPendingFrameWork() || Surface::hasPendingRenders()) {
        timeout = 0;
      }
      // EGL can queue Wayland events during rendering. Dispatch them before blocking.
      if (wl_display_prepare_read(display) != 0) {
        continue;
      }
      if (wl_display_flush(display) < 0) {
        if (errno != EAGAIN) {
          wl_display_cancel_read(display);
          return;
        }
        fds[0].events |= POLLOUT;
      }
      if (::poll(fds.data(), fds.size(), timeout) < 0) {
        const int error = errno;
        wl_display_cancel_read(display);
        if (error == EINTR) {
          continue;
        }
        throw std::runtime_error(std::strerror(error));
      }
      if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        wl_display_cancel_read(display);
        return;
      }
      if (fds[0].revents & POLLIN) {
        if (wl_display_read_events(display) < 0) {
          return;
        }
      } else {
        wl_display_cancel_read(display);
      }
      // Process lock transitions before handling new requests or dispatching queued keyboard input.
      if (events) {
        events->dispatch(fds[2].revents);
      }
      if (extra) {
        extra->dispatch(fds, extraStart);
      }
      glib.dispatch(fds, glibStart);
    }
  }
} // namespace pollen::desktop::prompt
