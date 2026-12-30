#include "recovery/watch.h"

#include "pollen_recovery.h"
#include "recovery/diagnostics.h"
#include "system/process/pid_fd.h"

#include <cerrno>
#include <csignal>
#include <gio/gio.h>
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

    // The launcher gives us one end of a private socketpair as stdin. A close
    // means the run ended, even if a new Desktop has already started (test_watch_session_end).
    bool activity(std::chrono::milliseconds timeout) {
      pollfd fd{STDIN_FILENO, POLLIN, 0};
      int rc;
      do {
        rc = ::poll(&fd, 1, static_cast<int>(timeout.count()));
      } while (rc < 0 && errno == EINTR);
      if (rc < 0) {
        throw std::system_error(errno, std::generic_category(), "Cannot wait for Desktop");
      }
      return rc > 0;
    }

    // Keep graphics resources out of the idle monitor. The prompt observes the
    // same socket without consuming the heartbeat that resets our deadline.
    bool restartRequested() {
      g_autoptr(GError) error = nullptr;
      g_autoptr(GSubprocess) prompt =
          g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_INHERIT, &error, "/proc/self/exe", kPromptOption, nullptr);
      if (!prompt || !g_subprocess_wait(prompt, nullptr, &error)) {
        std::println(stderr, "pollen-session: Cannot show Desktop recovery: {}", error->message);
        return false;
      }
      return g_subprocess_get_if_exited(prompt) && g_subprocess_get_exit_status(prompt) == POLLEN_RESTART_DESKTOP;
    }
  } // namespace

  void watchDesktop(bool withDiagnostics) {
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
    auto timeout = kTimeout;
    auto lastResponse = std::chrono::steady_clock::now();
    while (true) {
      if (activity(timeout)) {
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
        timeout = kTimeout;
        continue;
      }
      if (!restartRequested()) {
        timeout = kWaitAgain;
        continue;
      }
      // A late heartbeat or shutdown wins over a click. Only the session
      // supervisor starts a replacement and applies the usual failure budget.
      if (!activity(250ms)) {
        if (withDiagnostics) {
          const auto elapsed = std::chrono::steady_clock::now() - lastResponse - kHeartbeatInterval;
          markUnresponsive(kMonitorFd, std::chrono::duration_cast<std::chrono::seconds>(elapsed));
        }
        std::println(stderr, "pollen-session: Restart requested for unresponsive Desktop (PID {})", peer.pid);
        if (process::signalPidFd(desktop, SIGKILL) < 0 && errno != ESRCH) {
          throw std::system_error(errno, std::generic_category(), "Cannot stop unresponsive Desktop");
        }
        return;
      }
    }
  }
} // namespace pollen::desktop::recovery
