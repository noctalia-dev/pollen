#include "manager/handoff.h"

#include "manager/session.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <grp.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
#include <sys/pidfd.h>
}

namespace greeter::manager {
  namespace {
    // Only the unprivileged greeter reads login settings and decodes the public wallpaper.
    bool render(int fd, const Identity& user) {
      const auto parent = ::getpid();
      const auto child = ::fork();
      if (child < 0) {
        return false;
      }
      if (child == 0) {
        constexpr rlim_t limit = 128 * 1024 * 1024;
        const rlimit maximum{limit, limit};
        if (::setrlimit(RLIMIT_FSIZE, &maximum) == 0
            && ::dup2(fd, STDOUT_FILENO) >= 0
            && ::close_range(3, ~0U, 0) == 0
            && ::setgroups(0, nullptr) == 0
            && ::setresgid(user.gid, user.gid, user.gid) == 0
            && ::setresuid(user.uid, user.uid, user.uid) == 0
            && ::prctl(PR_SET_PDEATHSIG, SIGKILL) == 0
            && ::getppid() == parent
            && ::chdir("/") == 0
            && ::clearenv() == 0
            && ::setenv("HOME", user.home.c_str(), 1) == 0) {
          ::close(STDIN_FILENO);
          ::execl(POLLEN_LOGIN_UI, POLLEN_LOGIN_UI, "--handoff", nullptr);
        }
        ::_exit(126);
      }
      g_autofd int pidfd = ::pidfd_open(child, 0);
      pollfd exited{.fd = pidfd, .events = POLLIN};
      if (pidfd < 0 || ::poll(&exited, 1, 1500) != 1) {
        ::kill(child, SIGKILL);
      }
      int status = 0;
      pid_t result;
      do {
        result = ::waitpid(child, &status, 0);
      } while (result < 0 && errno == EINTR);
      return result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
  } // namespace

  bool sendFrame(int socket, const Identity& greeter) {
    g_autofd int file = ::memfd_create("login-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    char tag = 'F';
    if (file < 0
        || !render(file, greeter)
        || ::fcntl(file, F_ADD_SEALS, F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_WRITE | F_SEAL_SEAL) != 0) {
      std::fputs("pollen-login: public wallpaper unavailable\n", stderr);
      return ::send(socket, &tag, 1, MSG_NOSIGNAL) == 1;
    }
    iovec data{&tag, 1};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
    msghdr packet{.msg_iov = &data, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof(control)};
    auto* header = CMSG_FIRSTHDR(&packet);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(header), &file, sizeof(file));
    return ::sendmsg(socket, &packet, MSG_NOSIGNAL) == 1;
  }
} // namespace greeter::manager
