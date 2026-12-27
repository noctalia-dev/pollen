#include "manager/worker.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

extern "C" {
#include <sys/pidfd.h>
}

namespace greeter::manager {
  namespace {
    class Listener {
    public:
      bool open(uid_t uid) {
        char directory[] = "/run/pollen-login-XXXXXX";
        if (!::mkdtemp(directory)) {
          return false;
        }
        m_directory = directory;
        m_path = m_directory + "/socket";
        sockaddr_un address{.sun_family = AF_UNIX};
        std::memcpy(address.sun_path, m_path.c_str(), m_path.size() + 1);
        m_fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        return m_fd >= 0
            && ::bind(m_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0
            && ::chmod(m_path.c_str(), 0600) == 0
            && ::chown(m_path.c_str(), uid, static_cast<gid_t>(-1)) == 0
            && ::chmod(directory, 0711) == 0
            && ::listen(m_fd, 1) == 0;
      }

      int fd() const { return m_fd; }
      const std::string& path() const { return m_path; }

      ~Listener() {
        if (m_fd >= 0) {
          ::close(m_fd);
        }
        if (!m_directory.empty()) {
          ::unlink(m_path.c_str());
          ::rmdir(m_directory.c_str());
        }
      }

    private:
      int m_fd = -1;
      std::string m_directory;
      std::string m_path;
    };

    class Worker {
    public:
      Worker() = default;
      Worker(const Worker&) = delete;
      Worker& operator=(const Worker&) = delete;
      ~Worker() {
        if (m_control >= 0) {
          ::close(m_control);
        }
        if (m_child > 0) {
          ::kill(m_child, SIGTERM);
          if (!wait(2000) && m_child > 0) {
            ::kill(m_child, SIGKILL);
            reap();
          }
        }
        if (m_pidFd >= 0) {
          ::close(m_pidFd);
        }
      }

      template <typename Function> bool start(Function task) {
        int fds[2];
        if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) != 0) {
          return false;
        }
        const pid_t parent = ::getpid();
        m_child = ::fork();
        if (m_child == 0) {
          ::close(fds[0]);
          if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
            ::_exit(1);
          }
          ::_exit(task(fds[1]) ? 0 : 1);
        }
        ::close(fds[1]);
        m_control = fds[0];
        return m_child > 0 && (m_pidFd = ::pidfd_open(m_child, 0)) >= 0;
      }

      int control() const { return m_control; }
      int pidFd() const { return m_pidFd; }

      bool wait(int timeout) {
        pollfd child{.fd = m_pidFd, .events = POLLIN};
        return m_pidFd >= 0 && ::poll(&child, 1, timeout) == 1 && reap();
      }

    private:
      bool reap() {
        int status = 0;
        const pid_t child = std::exchange(m_child, -1);
        pid_t result;
        do {
          result = ::waitpid(child, &status, 0);
        } while (result < 0 && errno == EINTR);
        // A cancelled or denied attempt also exits unsuccessfully. Only a failed cycle is logged.
        return result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
      }

      int m_control = -1;
      int m_pidFd = -1;
      pid_t m_child = -1;
    };

    enum class Attempt { Retry, Finished, Failed };

    Attempt attempt(int watch, const Identity& greeter, pid_t compositor, Worker& screen, int client) {
      ucred peer{};
      socklen_t size = sizeof(peer);
      char active[32];
      if (::getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
          || size != sizeof(peer)
          || peer.uid != greeter.uid
          || ::getsid(peer.pid) != compositor
          || ::pread(watch, active, sizeof(active), 0) <= 0
          || !activeVT()) {
        return Attempt::Retry;
      }
      Worker worker;
      if (!worker.start([&](int control) { return runLogin(control, greeter.uid, client); })) {
        return Attempt::Failed;
      }
      // A VT change invalidates this attempt even if the user switches back before PAM finishes.
      pollfd events[]{{worker.control(), POLLIN, 0}, {watch, POLLPRI, 0}, {screen.pidFd(), POLLIN, 0}, {client, 0, 0}};
      const int ready = ::poll(events, 4, 120000);
      Control result{};
      if (ready <= 0
          || events[1].revents
          || !(events[0].revents & POLLIN)
          || ::recv(worker.control(), &result, sizeof(result), 0) != sizeof(result)
          || result != Control::Authorized
          || !activeVT()) {
        return Attempt::Retry;
      }
      const auto launch = Control::Launch;
      pollfd switched{.fd = watch, .events = POLLPRI};
      if (!screen.wait(10000)
          || stopping
          || ::poll(&switched, 1, 0) != 0
          || !activeVT()
          || ::send(worker.control(), &launch, sizeof(launch), MSG_NOSIGNAL) != sizeof(launch)) {
        std::fputs("pollen-login: handoff failed\n", stderr);
        return Attempt::Failed;
      }
      return worker.wait(-1) ? Attempt::Finished : Attempt::Failed;
    }

    bool cycle(int watch, const Identity& greeter) {
      Listener listener;
      Worker screen;
      if (!listener.open(greeter.uid)
          || !screen.start([&](int control) { return runGreeter(control, greeter, listener.path()); })) {
        return false;
      }
      pid_t compositor = 0;
      pollfd boot{.fd = screen.control(), .events = POLLIN};
      if (::poll(&boot, 1, 15000) != 1
          || ::recv(screen.control(), &compositor, sizeof(compositor), 0) != sizeof(compositor)
          || compositor <= 0) {
        return false;
      }
      while (!stopping) {
        pollfd events[]{{listener.fd(), POLLIN, 0}, {screen.pidFd(), POLLIN, 0}};
        if (::poll(events, 2, -1) <= 0 || events[1].revents) {
          return false;
        }
        int client = ::accept4(listener.fd(), nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
          return false;
        }
        auto result = attempt(watch, greeter, compositor, screen, client);
        ::close(client);
        if (result != Attempt::Retry) {
          return result == Attempt::Finished;
        }
      }
      return false;
    }
  } // namespace
} // namespace greeter::manager

int main(int argc, char*[]) {
  using namespace greeter::manager;
  struct sigaction action{};
  action.sa_handler = [](int) { stopping = 1; };
  const rlimit noCore{};
  if (argc != 1
      || ::getuid() != 0
      || ::geteuid() != 0
      || ::setrlimit(RLIMIT_CORE, &noCore) != 0
      || ::sigaction(SIGTERM, &action, nullptr) != 0
      || ::sigaction(SIGINT, &action, nullptr) != 0) {
    return EXIT_FAILURE;
  }
  const auto greeter = identity(POLLEN_LOGIN_ACCOUNT);
  const int lock = ::open("/run/pollen-login.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  const int watch = ::open("/sys/class/tty/tty0/active", O_RDONLY | O_CLOEXEC);
  if (!greeter || lock < 0 || watch < 0 || ::flock(lock, LOCK_EX | LOCK_NB) != 0 || !activeVT()) {
    std::fputs("pollen-login: expected a dedicated account and an available active VT\n", stderr);
    return EXIT_FAILURE;
  }
  int failures = 0;
  while (!stopping) {
    if (cycle(watch, *greeter)) {
      failures = 0;
    } else if (!stopping) {
      std::fputs("pollen-login: could not complete the session\n", stderr);
      if (++failures >= 3) {
        return EXIT_FAILURE;
      }
      ::sleep(1);
    }
  }
  return EXIT_SUCCESS;
}
