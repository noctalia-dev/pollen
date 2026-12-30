#include "recovery/watch.h"

#include "pollen_recovery.h"
#include "recovery/diagnostics.h"
#include "system/process/pid_fd.h"

#include <cerrno>
#include <csignal>
#include <gio/gio.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <poll.h>
#include <print>
#include <stdexcept>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>

namespace pollen::desktop::recovery {
  namespace {
    using namespace std::chrono_literals;
    constexpr auto kTimeout = kHeartbeatInterval + 30s;
    constexpr auto kWaitAgain = 60s;
    constexpr std::chrono::milliseconds kShutdownGrace = 2s;

    enum class Event { Desktop, Disconnected, Timeout };

    Event waitForActivity(int displayFd, std::chrono::milliseconds timeout) {
      pollfd fds[]{{STDIN_FILENO, POLLIN, 0}, {displayFd, 0, 0}};
      int rc;
      do {
        rc = ::poll(fds, 2, static_cast<int>(timeout.count()));
      } while (rc < 0 && errno == EINTR);
      if (rc < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot wait for Desktop");
      }
      if (fds[1].revents & POLLNVAL) {
        throw std::runtime_error("Invalid Wayland connection");
      }
      if (fds[1].revents & (POLLERR | POLLHUP)) {
        return Event::Disconnected;
      }
      return rc > 0 ? Event::Desktop : Event::Timeout;
    }

    void stopDesktop(int desktop) {
      if (process::signalPidFd(desktop, SIGKILL) < 0 && errno != ESRCH) {
        throw std::system_error(errno, std::generic_category(), "Cannot stop unresponsive Desktop");
      }
    }

    // A responsive Desktop closes the heartbeat socket during teardown. Give
    // it time to do so before the next login needs the lock (test_watch_frozen_logout).
    void finishLogout(int desktop) {
      pollfd heartbeat{STDIN_FILENO, 0, 0};
      int rc;
      do {
        rc = ::poll(&heartbeat, 1, static_cast<int>(kShutdownGrace.count()));
      } while (rc < 0 && errno == EINTR);
      if (rc < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot wait for Desktop shutdown");
      }
      if (rc == 0) {
        std::println(stderr, "pollen-session: Stopping unresponsive Desktop after Wayland disconnect");
        stopDesktop(desktop);
      }
    }

    // Keep graphics resources out of the idle monitor. The prompt observes the
    // same socket without consuming the heartbeat that resets our deadline.
    bool restartRequested(int displayFd) {
      g_autoptr(GError) error = nullptr;
      g_autoptr(GSubprocess) prompt =
          g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_INHERIT, &error, "/proc/self/exe", kPromptOption, nullptr);
      if (!prompt) {
        std::println(stderr, "pollen-session: Cannot show Desktop recovery: {}", error->message);
        return false;
      }
      // The prompt may itself stall, or connect just as the display is replaced.
      // Never let it hold up logout or outlive the original Wayland connection.
      g_autoptr(GMainLoop) loop = g_main_loop_new(nullptr, false);
      g_autoptr(GSource) disconnect = g_unix_fd_source_new(displayFd, static_cast<GIOCondition>(G_IO_HUP | G_IO_ERR));
      const auto closePrompt = +[](int, GIOCondition, gpointer data) -> gboolean {
        g_subprocess_force_exit(G_SUBPROCESS(data));
        return G_SOURCE_REMOVE;
      };
      g_source_set_callback(disconnect, G_SOURCE_FUNC(closePrompt), prompt, nullptr);
      g_source_attach(disconnect, nullptr);
      g_subprocess_wait_async(
          prompt, nullptr,
          [](GObject*, GAsyncResult*, gpointer data) { g_main_loop_quit(static_cast<GMainLoop*>(data)); }, loop
      );
      g_main_loop_run(loop);
      g_source_destroy(disconnect);
      return g_subprocess_get_if_exited(prompt) && g_subprocess_get_exit_status(prompt) == POLLEN_RESTART_DESKTOP;
    }
  } // namespace

  void watchDesktop(int displayFd, bool withDiagnostics) {
    int domain = 0;
    socklen_t length = sizeof(domain);
    if (displayFd <= STDERR_FILENO
        || ::getsockopt(displayFd, SOL_SOCKET, SO_DOMAIN, &domain, &length) < 0
        || domain != AF_UNIX) {
      throw std::runtime_error("Expected the Desktop Wayland socket");
    }
    ucred peer{};
    socklen_t size = sizeof(peer);
    if (::getsockopt(STDIN_FILENO, SOL_SOCKET, SO_PEERCRED, &peer, &size) < 0
        || peer.uid != ::getuid()
        || peer.pid <= 1
        || peer.pid != ::getppid()) {
      throw std::runtime_error("Expected a private connection from Desktop");
    }
    g_autofd int desktop = process::openPidFd(peer.pid);
    if (desktop < 0) {
      throw std::system_error(errno, std::generic_category(), "Cannot monitor Desktop");
    }
    if (peer.pid != ::getppid()) {
      return;
    }
    // Linux poll uses monotonic time. Allow one heartbeat interval first so
    // the full timeout elapses after the first missed heartbeat.
    std::chrono::milliseconds timeout = kTimeout;
    bool restart = false;
    auto lastResponse = std::chrono::steady_clock::now();
    while (true) {
      const auto event = waitForActivity(displayFd, timeout);
      if (event == Event::Disconnected) {
        finishLogout(desktop);
        return;
      }
      if (event == Event::Desktop) {
        char buffer[256];
        const auto count = ::recv(STDIN_FILENO, buffer, sizeof(buffer), 0);
        if (count < 0) {
          if (errno == EINTR || errno == EAGAIN) {
            continue;
          }
          throw std::system_error(errno, std::generic_category(), "Cannot read Desktop heartbeat");
        }
        if (count == 0) {
          return;
        }
        lastResponse = std::chrono::steady_clock::now();
        restart = false;
        timeout = kTimeout;
        continue;
      }
      if (!restart) {
        // A late heartbeat or shutdown wins over a click. Only the session
        // supervisor starts a replacement and applies the usual failure budget.
        restart = restartRequested(displayFd);
        timeout = restart ? 250ms : kWaitAgain;
        continue;
      }
      if (withDiagnostics) {
        const auto elapsed = std::chrono::steady_clock::now() - lastResponse - kHeartbeatInterval;
        markUnresponsive(kMonitorFd, std::chrono::duration_cast<std::chrono::seconds>(elapsed));
      }
      std::println(stderr, "pollen-session: Restart requested for unresponsive Desktop (PID {})", peer.pid);
      stopDesktop(desktop);
      return;
    }
  }
} // namespace pollen::desktop::recovery
