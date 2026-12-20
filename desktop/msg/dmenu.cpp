#include "msg/dmenu.h"

#include "cli/parse.h"
#include "cli/schema_msg.h"
#include "launcher/dmenu_socket_path.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <print>
#include <span>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

  [[nodiscard]] bool writeAll(int fd, const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
      const auto n = ::write(fd, data + sent, size - sent);
      if (n <= 0) {
        if (n < 0 && errno == EINTR) {
          continue;
        }
        return false;
      }
      sent += static_cast<std::size_t>(n);
    }
    return true;
  }

  std::string readAll(int fd) {
    std::string out;
    char buf[8192];
    for (;;) {
      const auto n = ::read(fd, buf, sizeof(buf));
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n <= 0) {
        return out;
      }
      out.append(buf, static_cast<std::size_t>(n));
    }
  }

} // namespace

int runDmenu(int argc, char* argv[]) {
  namespace cli = pollen::desktop::cli;
  const auto parsed = cli::parseOrReport(
      cli::msg::dmenu, "pollen-msg dmenu", std::span<char* const>{argv + 2, static_cast<std::size_t>(argc - 2)}
  );
  if (!parsed) {
    return 1;
  }
  if (parsed->helpRequested) {
    return 0;
  }
  const std::string prompt{parsed->value("--prompt")};
  const std::string items = readAll(STDIN_FILENO);

  const auto socketPath = pollen::desktop::launcher::resolveDmenuSocketPath();
  if (socketPath.path.empty()) {
    std::println(stderr, "error: {}", socketPath.error);
    return 1;
  }
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (socketPath.path.size() >= sizeof(addr.sun_path)) {
    std::println(stderr, "error: socket path too long");
    return 1;
  }
  std::memcpy(addr.sun_path, socketPath.path.c_str(), socketPath.path.size() + 1);

  const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    std::println(stderr, "error: socket() failed: {}", std::strerror(errno));
    return 1;
  }
  // Bound the connect and send, not the receive: the user may take any time to pick.
  timeval tv{.tv_sec = 2, .tv_usec = 0};
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
    std::println(stderr, "error: pollen-desktop is not running");
    ::close(fd);
    return 1;
  }
  // Protocol: one prompt line, then the item bytes until EOF; the reply is the pick.
  if (!writeAll(fd, prompt.data(), prompt.size())
      || !writeAll(fd, "\n", 1)
      || !writeAll(fd, items.data(), items.size())) {
    std::println(stderr, "error: write() failed: {}", std::strerror(errno));
    ::close(fd);
    return 1;
  }
  ::shutdown(fd, SHUT_WR);
  const std::string pick = readAll(fd);
  ::close(fd);

  if (pick.empty()) {
    return 1;
  }
  std::fputs(pick.c_str(), stdout);
  return 0;
}
