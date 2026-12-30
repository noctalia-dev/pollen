#include "recovery/heartbeat.h"

#include "core/log.h"
#include "recovery/diagnostics.h"
#include "recovery/watch.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <sys/socket.h>
#include <unistd.h>

namespace pollen::desktop::recovery {
  namespace {
    constexpr Logger kLog("recovery");
  }

  Heartbeat::~Heartbeat() {
    if (m_socket >= 0) {
      ::close(m_socket);
    }
  }

  void Heartbeat::start(const std::string& helper, int displayFd, RunDiagnostics& diagnostics) {
    // Watch the original connection for hangup without reading any Wayland events.
    // A replacement compositor can immediately reuse the same socket name.
    g_autofd int session = ::fcntl(displayFd, F_DUPFD_CLOEXEC, kMonitorFd + 1);
    if (session < 0) {
      kLog.warn("Cannot monitor the Wayland connection: {}", std::strerror(errno));
      return;
    }
    int sockets[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sockets) < 0) {
      kLog.warn("Cannot monitor Desktop: {}", std::strerror(errno));
      return;
    }
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    g_subprocess_launcher_take_stdin_fd(launcher, sockets[1]);
    const auto sessionArg = std::to_string(session);
    g_subprocess_launcher_take_fd(launcher, session, session);
    session = -1;
    const int fd = diagnostics.takeMonitorFd();
    if (fd >= 0) {
      g_subprocess_launcher_take_fd(launcher, fd, kMonitorFd);
    }
    g_autoptr(GError) error = nullptr;
    g_autoptr(GSubprocess) watcher = g_subprocess_launcher_spawn(
        launcher, &error, helper.c_str(), kWatchOption, sessionArg.c_str(), fd >= 0 ? kMonitorOption : nullptr, nullptr
    );
    if (!watcher) {
      kLog.warn("Cannot start Desktop monitor: {}", error->message);
      ::close(sockets[0]);
      return;
    }
    m_socket = sockets[0];
    // Only the main loop can prove it is responsive. Never block it on a slow monitor.
    m_timer.startRepeating(kHeartbeatInterval, [this] {
      if (::send(m_socket, ".", 1, MSG_NOSIGNAL) < 0 && errno != EAGAIN && errno != EINTR) {
        kLog.warn("Desktop monitor disconnected: {}", std::strerror(errno));
        m_timer.stop();
      }
    });
  }
} // namespace pollen::desktop::recovery
