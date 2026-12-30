#include "recovery/restart.h"

#include "core/application_identity.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <glib/gstdio.h>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace pollen::desktop::recovery {
  namespace {
    // Abstract sockets disappear on exit. The Wayland socket identity isolates nested sessions.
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

    int openSocket(bool listener) {
      const auto address = retryAddress();
      const auto* endpoint = reinterpret_cast<const sockaddr*>(&address);
      g_autofd int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      if (fd < 0) {
        throw std::runtime_error(std::strerror(errno));
      }
      if (listener) {
        if (bind(fd, endpoint, sizeof(address)) != 0 || listen(fd, 1) != 0) {
          throw std::runtime_error(std::strerror(errno));
        }
      } else if (connect(fd, endpoint, sizeof(address)) != 0) {
        throw std::runtime_error("No running or paused Pollen Desktop in this session");
      }
      return g_steal_fd(&fd);
    }
  } // namespace

  RestartListener::RestartListener(std::function<void()> onRestart)
      : m_onRestart(std::move(onRestart)), m_fd(openSocket(true)) {}

  RestartListener::~RestartListener() { ::close(m_fd); }

  void RestartListener::doAddPollFds(std::vector<pollfd>& fds) { fds.push_back({m_fd, POLLIN, 0}); }

  void RestartListener::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (fds[startIdx].revents & POLLIN) {
      acceptRequest();
    }
  }

  void RestartListener::acceptRequest() {
    g_autofd int peer = accept4(m_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    if (peer >= 0
        && getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &credentials, &size) == 0
        && credentials.uid == getuid()
        && send(peer, "1", 1, MSG_NOSIGNAL) == 1) {
      m_onRestart();
    }
  }

  void requestRestart() {
    g_autofd int fd = openSocket(false);
    pollfd response{fd, POLLIN, 0};
    char reply = 0;
    if (poll(&response, 1, 2000) <= 0 || read(fd, &reply, 1) != 1 || reply != '1') {
      throw std::runtime_error("Desktop did not acknowledge the restart request");
    }
  }

  bool takeSkipPlugins() {
    const auto name = applicationEnvVar("SKIP_PLUGINS");
    const char* value = std::getenv(name.c_str());
    const bool skip = value && std::string_view(value) == "1";
    ::unsetenv(name.c_str());
    return skip;
  }
} // namespace pollen::desktop::recovery
