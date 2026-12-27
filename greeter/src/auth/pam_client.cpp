#include "auth/pam_client.h"

#include "auth/pam_protocol.h"

#include <csignal>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <spawn.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <utility>

// Some libc headers omit C linkage for the pidfd declarations.
extern "C" {
#include <sys/pidfd.h>
}

namespace greeter {
  namespace {
    constexpr std::int64_t kTimeoutMs = 60'000;

    std::int64_t bootMs() {
      timespec time{};
      if (::clock_gettime(CLOCK_BOOTTIME, &time) < 0) {
        return -1;
      }
      return time.tv_sec * 1000 + time.tv_nsec / 1'000'000;
    }

    pid_t launchHelper(int fd) {
      std::error_code error;
      auto path = std::filesystem::read_symlink("/proc/self/exe", error);
      if (error || !path.is_absolute()) {
        return -1;
      }
      char name[] = POLLEN_PAM_HELPER;
      path.replace_filename(name);
      char* args[]{name, nullptr};
      char* env[]{nullptr};
      posix_spawn_file_actions_t files;
      if (::posix_spawn_file_actions_init(&files) != 0) {
        return -1;
      }
      posix_spawnattr_t attr;
      if (::posix_spawnattr_init(&attr) != 0) {
        ::posix_spawn_file_actions_destroy(&files);
        return -1;
      }
      sigset_t empty;
      pid_t child;
      // stdin belongs to Wayland. PAM modules must neither read it nor print to the greeter's logs.
      const bool started = ::sigemptyset(&empty) == 0
          && ::posix_spawnattr_setsigmask(&attr, &empty) == 0
          && ::posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK) == 0
          && ::posix_spawn_file_actions_adddup2(&files, fd, pam::kSocket) == 0
          && ::posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDWR, 0) == 0
          && ::posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDOUT_FILENO) == 0
          && ::posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDERR_FILENO) == 0
          && ::posix_spawn_file_actions_addclosefrom_np(&files, pam::kSocket + 1) == 0
          && ::posix_spawn(&child, path.c_str(), &files, &attr, args, env) == 0;
      ::posix_spawnattr_destroy(&attr);
      ::posix_spawn_file_actions_destroy(&files);
      return started ? child : -1;
    }

    pid_t waitFor(pid_t pid, int& status, int flags) {
      pid_t result;
      do {
        result = ::waitpid(pid, &status, flags);
      } while (result < 0 && errno == EINTR);
      return result;
    }
  } // namespace

  PamClient::PamClient(Conversation conversation) : m_conversation(std::move(conversation)) {}
  PamClient::~PamClient() { cancel(); }

  bool PamClient::start() {
    int sockets[2];
    if (m_socket >= 0 || ::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) < 0) {
      return false;
    }
    m_socket = sockets[0];
    const int enabled = 1;
    if (::setsockopt(m_socket, SOL_SOCKET, SO_PASSCRED, &enabled, sizeof(enabled)) == 0) {
      m_child = launchHelper(sockets[1]);
    }
    ::close(sockets[1]);
    const auto now = bootMs();
    if (m_child < 0 || (m_pidFd = ::pidfd_open(m_child, 0)) < 0 || now < 0) {
      cancel();
      return false;
    }
    m_state = State::Messages;
    m_deadline = now + kTimeoutMs;
    return true;
  }

  bool PamClient::login(std::string_view username, std::string_view session) {
    const auto* path = std::getenv(pam::kLoginSocket);
    sockaddr_un address{.sun_family = AF_UNIX};
    if (m_socket >= 0
        || !path
        || *path != '/'
        || std::strlen(path) >= sizeof(address.sun_path)
        || username.empty()
        || session.empty()) {
      return false;
    }
    std::memcpy(address.sun_path, path, std::strlen(path) + 1);
    m_socket = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    ucred peer{};
    socklen_t size = sizeof(peer);
    const auto now = bootMs();
    if (now < 0
        || m_socket < 0
        || ::connect(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
        || ::getsockopt(m_socket, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
        || size != sizeof(peer)
        || peer.uid != 0
        || !pam::sendFrame(m_socket, pam::Kind::Account, username)) {
      cancel();
      return false;
    }
    m_session = session;
    m_state = State::Messages;
    m_deadline = now + kTimeoutMs;
    return true;
  }

  void PamClient::cancel() {
    m_session.clear();
    if (m_socket >= 0) {
      ::close(std::exchange(m_socket, -1));
    }
    if (m_child > 0) {
      const pid_t child = std::exchange(m_child, -1);
      int status;
      if (waitFor(child, status, WNOHANG) == 0) {
        // The freshly spawned, unreaped child is ours even if pidfd_open failed.
        if (m_pidFd < 0 || (::pidfd_send_signal(m_pidFd, SIGKILL, nullptr, 0) < 0 && errno != ESRCH)) {
          ::kill(child, SIGKILL);
        }
        waitFor(child, status, 0);
      }
    }
    if (m_pidFd >= 0) {
      ::close(std::exchange(m_pidFd, -1));
    }
  }

  void PamClient::activity() {
    if (m_socket >= 0 && m_state == State::Question) {
      const auto now = bootMs();
      if (now >= 0 && now < m_deadline) {
        m_deadline = now + kTimeoutMs;
      }
    }
  }

  bool PamClient::answer(std::string_view value) {
    const auto now = bootMs();
    if (m_socket < 0
        || m_state != State::Question
        || now < 0
        || now >= m_deadline
        || !pam::awaitingPeer(m_socket)
        || !pam::sendFrame(m_socket, pam::Kind::Answer, value)) {
      cancel();
      return false;
    }
    m_state = State::Messages;
    m_deadline = now + kTimeoutMs;
    return true;
  }

  int PamClient::pollTimeoutMs() const {
    if (m_socket < 0) {
      return -1;
    }
    const auto now = bootMs();
    return now < 0 || now >= m_deadline ? 0 : static_cast<int>(m_deadline - now);
  }

  void PamClient::doAddPollFds(std::vector<pollfd>& fds) {
    if (m_socket >= 0) {
      fds.push_back({.fd = m_state == State::Exit ? m_pidFd : m_socket, .events = POLLIN});
    }
  }

  void PamClient::finish(Message result) {
    cancel();
    m_conversation(result, {});
  }

  void PamClient::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (m_socket < 0) {
      return;
    }
    const auto now = bootMs();
    if (now < 0 || now >= m_deadline) {
      return finish(Message::Failed);
    }
    if (startIdx >= fds.size() || !fds[startIdx].revents) {
      return;
    }
    pam::Frame frame;
    if (m_state == State::Exit) {
      int status;
      const pid_t result = waitFor(m_child, status, WNOHANG);
      if (result == 0) {
        return;
      }
      const auto child = std::exchange(m_child, -1);
      // greeter-auth: a success packet alone cannot authorize unlock. It must be the last packet.
      const bool success = result == child
          && WIFEXITED(status)
          && WEXITSTATUS(status) == EXIT_SUCCESS
          && frame.receive(m_socket, child) == pam::Read::Closed;
      return finish(success ? Message::Success : Message::Failed);
    }
    const auto read = frame.receive(m_socket, m_child > 0 ? m_child : 0);
    if (read == pam::Read::NotReady) {
      return; // A key event can replace the attempt after poll returned.
    }
    if (read == pam::Read::Packet && m_state == State::Starting && frame.kind() == pam::Kind::Result) {
      return finish(frame.text() == pam::kSuccess ? Message::Success : Message::Failed);
    }
    if (read != pam::Read::Packet || m_state != State::Messages) {
      return finish(Message::Failed);
    }
    m_deadline = now + kTimeoutMs;
    switch (frame.kind()) {
    case pam::Kind::Secret:
    case pam::Kind::Visible:
      m_state = State::Question;
      return m_conversation(frame.kind() == pam::Kind::Secret ? Message::Secret : Message::Visible, frame.text());
    case pam::Kind::Info:
      return m_conversation(Message::Info, frame.text());
    case pam::Kind::Error:
      return m_conversation(Message::Error, frame.text());
    case pam::Kind::Ready:
      // Only a live login attempt may commit the selected session. Closing the socket cancels it.
      if (m_session.empty()
          || !frame.text().empty()
          || !pam::awaitingPeer(m_socket)
          || !pam::sendFrame(m_socket, pam::Kind::Session, m_session)) {
        return finish(Message::Failed);
      }
      m_state = State::Starting;
      return;
    case pam::Kind::Account:
    case pam::Kind::Session:
    case pam::Kind::Answer:
      return finish(Message::Failed);
    case pam::Kind::Result:
      if (m_child < 0 || frame.text() != pam::kSuccess) {
        return finish(Message::Failed);
      }
      m_state = State::Exit;
      return;
    }
  }
} // namespace greeter
