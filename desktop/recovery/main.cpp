#include "app/shell_identity.h"
#include "core/deferred_call.h"
#include "core/timer_manager.h"
#include "recovery/dialog.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"

#include <cerrno>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <glib/gstdio.h>
#include <memory>
#include <poll.h>
#include <print>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-client.h>

namespace {
  using namespace pollen::desktop::recovery;

  // Only a stopped Desktop accepts retries. An abstract address disappears on
  // exit, and the Wayland socket identity keeps nested sessions independent.
  sockaddr_un retryAddress() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const char* display = std::getenv("WAYLAND_DISPLAY");
    struct stat status{};
    if (!runtime
        || !display
        || ::stat((std::filesystem::path(runtime) / display).c_str(), &status) != 0
        || !S_ISSOCK(status.st_mode)) {
      throw std::runtime_error("No active Wayland session");
    }
    const auto name = std::format("pollen-recovery-{}-{}-{}", getuid(), status.st_dev, status.st_ino);
    sockaddr_un address{.sun_family = AF_UNIX};
    name.copy(address.sun_path + 1, sizeof(address.sun_path) - 1);
    return address;
  }

  bool acceptRetry(int listener) {
    g_autofd int peer = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    return peer >= 0
        && getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &credentials, &size) == 0
        && credentials.uid == getuid()
        && send(peer, "1", 1, MSG_NOSIGNAL) == 1;
  }

  bool waitForRestart(int listener) {
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to Wayland");
    }
    std::unique_ptr<Dialog> dialog;
    try {
      dialog = std::make_unique<Dialog>(connection);
    } catch (const std::exception& e) {
      std::println(stderr, "Cannot show Desktop recovery: {}", e.what());
    }

    auto* display = connection.display();
    for (;;) {
      if (wl_display_dispatch_pending(display) < 0) {
        return false;
      }
      DeferredCall::drainWakeFd();
      for (auto& task : DeferredCall::takePending()) {
        task();
      }
      TimerManager::instance().tick();
      Surface::drainPendingFrameWork();
      Surface::drainPendingRenders();
      if (dialog && dialog->choice() == Choice::Restart) {
        return true;
      }
      if (dialog && dialog->choice() == Choice::Dismiss) {
        // Release the panel and GPU resources. Keep listening for a manual retry until logout.
        dialog.reset();
      }
      pollfd fds[] = {
          {wl_display_get_fd(display), POLLIN, 0}, {listener, POLLIN, 0}, {DeferredCall::wakeFd(), POLLIN, 0}
      };
      // EGL can queue Wayland events during rendering. Dispatch them before blocking.
      if (wl_display_prepare_read(display) != 0) {
        continue;
      }
      if (wl_display_flush(display) < 0) {
        if (errno != EAGAIN) {
          wl_display_cancel_read(display);
          return false;
        }
        fds[0].events |= POLLOUT;
      }
      const int timeout =
          Surface::hasPendingFrameWork() || Surface::hasPendingRenders() ? 0 : TimerManager::instance().pollTimeoutMs();
      if (poll(fds, 3, timeout) < 0) {
        const int error = errno;
        wl_display_cancel_read(display);
        if (error == EINTR) {
          continue;
        }
        throw std::runtime_error(std::strerror(error));
      }
      if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        wl_display_cancel_read(display);
        return false;
      }
      if (fds[0].revents & POLLIN) {
        if (wl_display_read_events(display) < 0) {
          return false;
        }
      } else {
        wl_display_cancel_read(display);
      }
      if ((fds[1].revents & POLLIN) && acceptRetry(listener)) {
        return true;
      }
    }
  }
} // namespace

int main(int argc, char** argv) {
  try {
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--restart")) {
      return 2;
    }
    const auto address = retryAddress();
    const auto* endpoint = reinterpret_cast<const sockaddr*>(&address);
    g_autofd int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
      throw std::runtime_error(std::strerror(errno));
    }
    if (argc == 2) {
      pollfd response{fd, POLLIN, 0};
      char reply = 0;
      if (connect(fd, endpoint, sizeof(address)) != 0
          || poll(&response, 1, 2000) <= 0
          || read(fd, &reply, 1) != 1
          || reply != '1') {
        throw std::runtime_error("Desktop is not waiting for a restart in this session");
      }
      return 0;
    }
    if (bind(fd, endpoint, sizeof(address)) != 0 || listen(fd, 1) != 0) {
      throw std::runtime_error(std::strerror(errno));
    }
    std::setlocale(LC_ALL, "");
    setApplicationIdentity(shellApplicationIdentity());
    return waitForRestart(fd) ? 0 : 1;
  } catch (const std::exception& e) {
    std::println(stderr, "pollen-session: {}", e.what());
    return 1;
  }
}
