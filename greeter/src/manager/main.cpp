#include "auth/attempt.h"
#include "auth/pam_protocol.h"
#include "login/config_file.h"
#include "manager/handoff.h"
#include "manager/worker.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <print>
#include <sys/file.h>
#include <sys/prctl.h>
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
    // Bounds a PAM module that never returns. Far above any failure delay.
    constexpr int kPamExitMs = 15000;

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
            && ::listen(m_fd, 16) == 0;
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

    bool unchanged(int watch) {
      pollfd event{.fd = watch, .events = POLLPRI};
      return watch < 0 || ::poll(&event, 1, 0) == 0;
    }

    template <typename T> bool receive(int fd, T& value, int timeout) {
      pollfd event{.fd = fd, .events = POLLIN};
      return fd >= 0
          && ::poll(&event, 1, timeout) == 1
          && (event.revents & POLLIN)
          && ::recv(fd, &value, sizeof(value), MSG_TRUNC | MSG_DONTWAIT) == sizeof(value);
    }

    class Worker {
    public:
      Worker() = default;
      Worker(const Worker&) = delete;
      Worker& operator=(const Worker&) = delete;
      ~Worker() {
        terminate();
        if (m_pidFd >= 0) {
          ::close(m_pidFd);
        }
      }

      void terminate(int timeout = 2000, bool scan = false) {
        release();
        if (m_control >= 0) {
          ::close(std::exchange(m_control, -1));
        }
        if (m_child > 0) {
          ::kill(m_child, SIGTERM);
          if (scan) {
            // The unreaped scan worker owns this group, including any camera subprocess.
            ::kill(-m_child, SIGTERM);
          }
          if (!wait(timeout) && m_child > 0) {
            if (scan) {
              ::kill(-m_child, SIGKILL);
            }
            ::kill(m_child, SIGKILL);
            reap();
          }
        }
      }

      // Ends a transaction that did not succeed on PAM's terms. The worker must
      // return from pam_authenticate by itself: a signal would cut PAM's failure
      // delay short and let the next guess start at once.
      void conclude() {
        if (m_control >= 0) {
          ::close(std::exchange(m_control, -1));
        }
        if (m_child > 0 && !wait(kPamExitMs)) {
          terminate(50);
        }
      }

      template <typename Function> bool start(Function task, int client = -1) {
        int fds[2];
        if (!m_transition.open(0) || ::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) != 0) {
          return false;
        }
        const pid_t parent = ::getpid();
        m_child = ::fork();
        if (m_child == 0) {
          // The incoming session must not keep the retiring worker or its sockets alive.
          const auto control = static_cast<unsigned>(fds[1]);
          const auto first = client < 0 ? control : static_cast<unsigned>(client);
          if ((first > 3 && ::close_range(3, first - 1, 0) != 0)
              || (control > first + 1 && ::close_range(first + 1, control - 1, 0) != 0)
              || ::close_range(control + 1, ~0U, 0) != 0) {
            ::_exit(1);
          }
          if (::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || ::getppid() != parent) {
            ::_exit(1);
          }
          ::_exit(task(fds[1], m_transition.path()) ? 0 : 1);
        }
        ::close(fds[1]);
        m_control = fds[0];
        return m_child > 0 && (m_pidFd = ::pidfd_open(m_child, 0)) >= 0;
      }

      int control() const { return m_control; }
      int pidFd() const { return m_pidFd; }
      int handoffFd() const { return m_peer; }

      pid_t launch(int from, int vt, const Identity& greeter, int watch = -1) {
        Prepared prepared{};
        const auto launch = Control::Launch;
        pid_t child = 0;
        if (!receive(m_control, prepared, 15000)
            || !prepared.owner
            || stopping
            || !unchanged(watch)
            || !Terminal::activate(from, vt)
            || ::send(m_control, &launch, sizeof(launch), MSG_NOSIGNAL) != sizeof(launch)
            || !receive(m_control, child, 3000)
            || child <= 0) {
          return -1;
        }
        // Only the private PAM worker can authorize a session. This socket coordinates timing.
        pollfd events[]{{m_transition.fd(), POLLIN, 0}, {m_pidFd, POLLIN, 0}};
        // This includes the session launcher and user services before Umbriel starts.
        // Keep the shorter probe for desktops that can start without a handoff.
        const int ready = ::poll(events, 2, prepared.requiresHandoff ? 15000 : 4000);
        if (ready == 0 && !prepared.requiresHandoff) {
          std::fputs("pollen-login: session started without handoff support\n", stderr);
          return child;
        }
        if (ready == 0) {
          std::fputs("pollen-login: timed out waiting for the compositor\n", stderr);
        }
        if (ready <= 0 || events[1].revents || !(events[0].revents & POLLIN)) {
          return -1;
        }
        m_peer = ::accept4(m_transition.fd(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        ucred peer{};
        socklen_t size = sizeof(peer);
        char tag{};
        if (m_peer < 0
            || ::getsockopt(m_peer, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
            || size != sizeof(peer)
            || peer.uid != prepared.owner
            || (prepared.owner == greeter.uid && peer.pid != child)
            || !sendFrame(m_peer, greeter)
            || !receive(m_peer, tag, 3000)
            || tag != 'R'
            || activeTerminal() != vt) {
          std::fputs("pollen-login: compositor did not take over the terminal\n", stderr);
          return -1;
        }
        return child;
      }

      bool desktopEnding(const Identity& greeter) {
        if (m_peer < 0) {
          return wait(-1);
        }
        pollfd events[]{{m_peer, POLLIN, 0}, {m_pidFd, POLLIN, 0}};
        if (::poll(events, 2, -1) <= 0) {
          return false;
        }
        if (events[1].revents || !(events[0].revents & POLLIN)) {
          return wait(-1);
        }
        return handoff(greeter, 0);
      }

      bool handoff(const Identity& greeter, int timeout) {
        char tag{};
        return receive(m_peer, tag, timeout)
            && tag == 'P'
            && sendFrame(m_peer, greeter)
            && receive(m_peer, tag, 3000)
            && tag == 'E';
      }

      bool running() const {
        pollfd child{.fd = m_pidFd, .events = POLLIN};
        return m_child > 0 && ::poll(&child, 1, 0) == 0;
      }

      void retire() {
        release();
        if (m_child > 0 && !wait(3000)) {
          std::fputs("pollen-login: outgoing session did not exit cleanly\n", stderr);
        }
      }

    private:
      void release() {
        if (m_peer >= 0) {
          ::send(m_peer, "D", 1, MSG_NOSIGNAL);
          ::close(std::exchange(m_peer, -1));
        }
      }

      bool wait(int timeout) {
        pollfd child{.fd = m_pidFd, .events = POLLIN};
        return m_child > 0 && m_pidFd >= 0 && ::poll(&child, 1, timeout) == 1 && reap();
      }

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

      Listener m_transition;
      int m_peer = -1;
      int m_control = -1;
      int m_pidFd = -1;
      pid_t m_child = -1;
    };

    struct Desktop {
      Terminal terminal;
      std::unique_ptr<Worker> worker;
    };

    enum class Attempt { Retry, Finished, Failed };

    Attempt attempt(
        int watch, const LoginPolicy& policy, pid_t compositor, Worker& screen, int client, int previous,
        std::unique_ptr<Desktop>& desktop
    ) {
      const auto& greeter = policy.greeter;
      ucred peer{};
      socklen_t size = sizeof(peer);
      char active[32];
      if (::getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
          || size != sizeof(peer)
          || peer.uid != greeter.uid
          || ::getsid(peer.pid) != compositor
          || ::pread(watch, active, sizeof(active), 0) <= 0
          || activeTerminal() != kVT) {
        return Attempt::Retry;
      }
      const pam::AttemptClock clock;
      auto candidate = std::make_unique<Desktop>();
      pollfd request{client, POLLIN, 0};
      pam::Frame account;
      if (::poll(&request, 1, 3000) != 1
          || request.revents != POLLIN
          || account.receive(client) != pam::Read::Packet
          || account.kind() != pam::Kind::Account
          || account.text().empty()
          || account.text().size() > 256
          || !pam::awaitingPeer(client)
          || !unchanged(watch)
          || !pam::installed(kLogin)) {
        return Attempt::Retry;
      }
      if (!candidate->terminal.reserve(previous)) {
        std::fputs("pollen-login: no free terminal for the desktop\n", stderr);
        return Attempt::Retry;
      }
      const auto start = [&](Method method) {
        auto worker = std::make_unique<Worker>();
        if (!worker->start(
                [&](int control, const std::string& path) {
                  return runLogin(
                      control, policy, client, account.text(), method, {candidate->terminal.number(), path}
                  );
                },
                client
            )) {
          worker.reset();
        }
        return worker;
      };
      auto primary = start(Method::Interactive);
      if (!primary) {
        return Attempt::Failed;
      }
      auto fingerprint = pam::installed(pam::kLoginFingerprint) ? start(Method::Fingerprint) : nullptr;
      std::unique_ptr<Worker> face;
      const auto selected = awaitAuthentication(
          primary->control(), fingerprint ? fingerprint->control() : -1, client, watch, screen.pidFd(), [&] {
            if (pam::installed(pam::kLoginFace)
                && clock.awake()
                && !stopping
                && unchanged(watch)
                && activeTerminal() == kVT) {
              face = start(Method::Face);
            }
            return face ? face->control() : -1;
          }
      );
      if (selected == Method::Interactive) {
        candidate->worker.swap(primary);
      } else if (selected == Method::Fingerprint) {
        candidate->worker.swap(fingerprint);
      } else if (selected == Method::Face) {
        candidate->worker.swap(face);
      }
      // Close the grant channel first so a finished worker can end PAM normally.
      // A scan takes no typed guesses, and a reader may block for a long time.
      for (auto* scan : {fingerprint.get(), face.get()}) {
        if (scan) {
          scan->terminate(50, true);
        }
      }
      if (primary) {
        if (selected) {
          primary->terminate(50);
        } else {
          // Wake a worker that waits for an answer. The next attempt is not
          // accepted until this one has ended.
          ::shutdown(client, SHUT_RDWR);
          primary->conclude();
        }
      }
      if (!candidate->worker
          || !clock.awake()
          || stopping
          || !unchanged(watch)
          || activeTerminal() != kVT
          || !screen.running()) {
        return Attempt::Retry;
      }
      auto& worker = *candidate->worker;
      const auto select = Control::Select;
      if (::send(worker.control(), &select, sizeof(select), MSG_NOSIGNAL) != sizeof(select)) {
        return Attempt::Retry;
      }
      // A VT change invalidates this attempt even if the user switches back before PAM finishes.
      pollfd events[]{{worker.control(), POLLIN, 0}, {watch, POLLPRI, 0}, {screen.pidFd(), POLLIN, 0}};
      const int ready = ::poll(events, 3, 5000);
      Control result{};
      if (ready <= 0
          || events[1].revents
          || events[2].revents
          || !(events[0].revents & POLLIN)
          || ::recv(worker.control(), &result, sizeof(result), 0) != sizeof(result)
          || !clock.awake()
          || result != Control::Authorized
          || activeTerminal() != kVT) {
        return Attempt::Retry;
      }
      const auto prepare = Control::Prepare;
      // A compositor exit alone cannot confirm a successful login handoff.
      if (!screen.handoff(greeter, 10000)
          || stopping
          || !clock.awake()
          || !unchanged(watch)
          || activeTerminal() != kVT
          || ::send(worker.control(), &prepare, sizeof(prepare), MSG_NOSIGNAL) != sizeof(prepare)) {
        std::fputs("pollen-login: handoff failed\n", stderr);
        return Attempt::Failed;
      }
      const auto vt = candidate->terminal.number();
      const auto started = worker.launch(kVT, vt, greeter, watch) > 0;
      // An application that never acquired the seat can leave our new VT in
      // unmanaged graphics mode. The kernel refuses to switch away in that state.
      if (!started) {
        worker.terminate();
        Terminal::restore(vt);
      }
      screen.retire();
      Terminal::restore(kVT);
      if (!started) {
        std::fputs("pollen-login: desktop failed to start\n", stderr);
        if (activeTerminal() == vt) {
          desktop = std::move(candidate);
        }
        return Attempt::Failed;
      }
      desktop = std::move(candidate);
      return Attempt::Finished;
    }

    // Leave other terminals alone, including a manual switch during logout.
    int awaitTerminal(int watch, int previous) {
      while (!stopping) {
        char active[32];
        if (::pread(watch, active, sizeof(active), 0) <= 0) {
          break;
        }
        const int current = activeTerminal();
        if (current == kVT || current == previous) {
          return current;
        }
        pollfd event{.fd = watch, .events = POLLPRI};
        if (::poll(&event, 1, -1) <= 0) {
          break;
        }
      }
      return -1;
    }

    bool cycle(int watch, const LoginPolicy& policy, std::unique_ptr<Desktop>& desktop) {
      const auto& greeter = policy.greeter;
      const auto previous = desktop ? desktop->terminal.number() : kVT;
      if (desktop && !desktop->worker->running()) {
        Terminal::restore(previous);
      }
      const int from = awaitTerminal(watch, previous);
      Listener listener;
      Worker screen;
      if (from < 0 || !listener.open(greeter.uid) || !screen.start([&](int control, const std::string& path) {
            return runGreeter(control, greeter, listener.path(), {kVT, path});
          })) {
        return false;
      }
      const auto compositor = screen.launch(from, kVT, greeter, watch);
      if (compositor <= 0) {
        return false;
      }
      if (desktop) {
        desktop->worker->retire();
        Terminal::restore(previous);
        Terminal::restoreCursor(previous);
        desktop.reset();
      }
      while (!stopping) {
        // An unsolicited shutdown must not leave the compositor waiting for
        // a wallpaper while we wait for another login request.
        pollfd events[]{{listener.fd(), POLLIN, 0}, {screen.pidFd(), POLLIN, 0}, {screen.handoffFd(), POLLIN, 0}};
        if (::poll(events, 3, -1) <= 0 || events[1].revents || events[2].revents) {
          return false;
        }
        int client = ::accept4(listener.fd(), nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
          return false;
        }
        auto result = attempt(watch, policy, compositor, screen, client, previous, desktop);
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
  // No core dumps of the manager or its workers. Unlike RLIMIT_CORE this also
  // covers piped core handlers, and exec resets it for the user's session.
  if (argc != 1
      || ::getuid() != 0
      || ::geteuid() != 0
      || ::prctl(PR_SET_DUMPABLE, 0) != 0
      || ::sigaction(SIGTERM, &action, nullptr) != 0
      || ::sigaction(SIGINT, &action, nullptr) != 0) {
    return EXIT_FAILURE;
  }
  // Check both required policies before touching the seat. The worker checks
  // its policy again for every PAM transaction.
  if (const auto* service = unavailablePolicy()) {
    std::println(
        stderr, "pollen-login: missing or invalid required PAM policy {}/{}", greeter::pam::kPolicyDir, service
    );
    return EXIT_FAILURE;
  }
  const auto config = greeter::ConfigFile::read();
  if (!config) {
    std::println(stderr, "pollen-login: {}: {}", greeter::files::configPath, config.error());
    return EXIT_FAILURE;
  }
  const auto greeter = identity(config->user.empty() ? POLLEN_LOGIN_ACCOUNT : config->user);
  if (!greeter) {
    std::fputs("pollen-login: greeter.user must name an existing unprivileged account\n", stderr);
    return EXIT_FAILURE;
  }
  const int lock = ::open("/run/pollen-login.lock", O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
  const int watch = ::open(greeter::pam::kActiveTerminal, O_RDONLY | O_CLOEXEC);
  if (lock < 0 || watch < 0 || ::flock(lock, LOCK_EX | LOCK_NB) != 0) {
    std::fputs("pollen-login: expected exclusive access to seat0\n", stderr);
    return EXIT_FAILURE;
  }
  if (!Terminal::start(watch, stopping)) {
    if (stopping) {
      return EXIT_SUCCESS;
    }
    std::fputs("pollen-login: cannot prepare the login terminal\n", stderr);
    return EXIT_FAILURE;
  }
  std::unique_ptr<Desktop> desktop;
  int failures = 0;
  while (!stopping) {
    if (cycle(watch, {*greeter, config->keyring}, desktop)) {
      if (!stopping && !desktop->worker->desktopEnding(*greeter) && !stopping) {
        std::fputs("pollen-login: desktop ended without a handoff\n", stderr);
      }
      failures = 0;
    } else if (!stopping) {
      std::fputs("pollen-login: could not complete the session\n", stderr);
      if (++failures >= 3) {
        break;
      }
      if (!desktop || failures > 1) {
        ::sleep(1);
      }
    }
  }
  desktop.reset();
  Terminal::restoreCursor(kVT);
  return stopping ? EXIT_SUCCESS : EXIT_FAILURE;
}
