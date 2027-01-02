#include "auth/pam_client.h"

#include "auth/pam_protocol.h"

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <utility>

// Some libc headers omit C linkage for the pidfd declarations.
extern "C" {
#include <sys/pidfd.h>
}

namespace greeter {
  namespace {
    using pam::bootMs;
    using pam::kTimeoutMs;

    // Above the descriptors the helper receives, so that setting those up cannot clobber it.
    int authLock() {
      static const int lock = [] {
        const int file = ::memfd_create("pollen-auth-lock", MFD_CLOEXEC);
        const int moved = file < 0 ? -1 : ::fcntl(file, F_DUPFD_CLOEXEC, 10);
        if (file >= 0) {
          ::close(file);
        }
        return moved;
      }();
      return lock;
    }

    pid_t launchHelper(int fd, const char* option) {
      std::error_code error;
      auto path = std::filesystem::read_symlink("/proc/self/exe", error);
      if (error || !path.is_absolute()) {
        return -1;
      }
      char name[] = POLLEN_PAM_HELPER;
      path.replace_filename(name);
      char* args[]{name, const_cast<char*>(option), nullptr};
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
          && ::posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | (option ? POSIX_SPAWN_SETPGROUP : 0)) == 0
          && ::posix_spawn_file_actions_adddup2(&files, fd, pam::kSocket) == 0
          && ::posix_spawn_file_actions_adddup2(&files, authLock(), pam::kLock) == 0
          && ::posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDWR, 0) == 0
          && ::posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDOUT_FILENO) == 0
          && ::posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDERR_FILENO) == 0
          && ::posix_spawn_file_actions_addclosefrom_np(&files, pam::kLock + 1) == 0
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

  PamClient::PamClient(Conversation conversation)
      : m_conversation(std::move(conversation)), m_primary([this](Message kind, std::string_view text) {
          if (kind == Message::Expired || kind == Message::Failed || kind == Message::Success) {
            cancel();
          }
          m_conversation(kind, text);
        }),
        m_fingerprint([this](Message kind, std::string_view text) { scanMessage(m_fingerprint, kind, text); }),
        m_face([this](Message kind, std::string_view text) { scanMessage(m_face, kind, text); }) {}

  PamClient::~PamClient() { cancel(); }

  void PamClient::scanMessage(Channel& scan, Message kind, std::string_view text) {
    if (kind == Message::Success) {
      cancel();
      return m_conversation(kind, {});
    }
    // Each reader owns only its status line. A rejected or unavailable scan
    // leaves the other reader and the interactive conversation alone.
    if (kind != Message::ScanInfo
        && kind != Message::ScanError
        && kind != Message::FaceInfo
        && kind != Message::FaceError) {
      scan.cancel();
      kind = &scan == &m_face ? Message::FaceInfo : Message::ScanInfo;
      text = {};
    }
    m_conversation(kind, text);
  }

  bool PamClient::start(bool fingerprint) {
    if (!m_primary.start()) {
      return false;
    }
    m_clock = {};
    // The manager watches its own VT at login. For unlock, observe the kernel's VT
    // notification even if focus is unchanged during a scan.
    m_terminal = ::open(pam::kActiveTerminal, O_RDONLY | O_CLOEXEC);
    if (m_terminal >= 0) {
      char name[32];
      const auto n = ::read(m_terminal, name, sizeof(name));
      const auto* vt = std::getenv("XDG_VTNR");
      if (n <= 0
          || (vt && *vt && std::string_view(name, static_cast<std::size_t>(n)) != "tty" + std::string(vt) + "\n")) {
        cancel();
        return false;
      }
    }
    m_faceAttempt = Face::Unlock;
    if (fingerprint && !m_fingerprint.start(pam::kFingerprintOption)) {
      // The interactive helper remains available if the reader cannot start.
      m_conversation(Message::ScanInfo, {});
    }
    return true;
  }

  bool PamClient::startFace() {
    // One scan per attempt, even if the pointer keeps moving after rejection (greeter-auth).
    const auto attempt = std::exchange(m_faceAttempt, Face::Idle);
    if (attempt == Face::Idle || !m_clock.awake() || m_primary.pollTimeoutMs() <= 0) {
      return false;
    }
    return attempt == Face::Login ? m_primary.requestFace() : m_face.start(pam::kFaceOption);
  }

  const char* PamClient::loginSocket() {
    const auto* path = std::getenv(pam::kLoginSocket);
    return path && path[0] == '/' && std::strlen(path) < sizeof(sockaddr_un::sun_path) ? path : nullptr;
  }

  bool PamClient::login(std::string_view username, std::string_view session) {
    m_clock = {};
    if (!m_primary.login(username, session)) {
      return false;
    }
    m_faceAttempt = Face::Login;
    return true;
  }

  void PamClient::activity() { m_primary.activity(); }

  bool PamClient::answer(std::string_view value) {
    m_faceAttempt = Face::Idle;
    if (m_clock.awake() && m_primary.answer(value)) {
      return true;
    }
    cancel();
    return false;
  }

  void PamClient::closeTerminal() {
    if (m_terminal >= 0) {
      ::close(std::exchange(m_terminal, -1));
    }
  }

  void PamClient::cancel() {
    m_faceAttempt = Face::Idle;
    closeTerminal();
    m_primary.cancel();
    m_fingerprint.cancel();
    m_face.cancel();
  }

  int PamClient::pollTimeoutMs() const {
    auto timeout = m_primary.pollTimeoutMs();
    for (const auto* scan : {&m_fingerprint, &m_face}) {
      if (scan->running()) {
        timeout = std::min(timeout, scan->pollTimeoutMs());
      }
    }
    return timeout;
  }

  void PamClient::doAddPollFds(std::vector<pollfd>& fds) {
    if (m_terminal >= 0) {
      fds.push_back({.fd = m_terminal, .events = POLLPRI});
    }
    for (auto* channel : {&m_primary, &m_fingerprint, &m_face}) {
      channel->addPollFds(fds);
    }
    // Only the interactive helper accepts answers and can outlive cancellation.
    m_primary.addRetiredFds(fds);
  }

  void PamClient::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    m_primary.reapRetired();
    const bool switched = m_terminal >= 0 && startIdx < fds.size() && fds[startIdx].revents != 0;
    if (m_primary.pollTimeoutMs() >= 0 && (switched || !m_clock.awake())) {
      const auto result = m_primary.question() ? Message::Expired : Message::Failed;
      cancel();
      return m_conversation(result, {});
    }
    if (m_terminal >= 0) {
      ++startIdx;
    }
    for (auto* channel : {&m_primary, &m_fingerprint, &m_face}) {
      if (channel->running()) {
        channel->dispatch(fds, startIdx++);
      }
    }
  }

  PamClient::Channel::Channel(Conversation conversation) : m_conversation(std::move(conversation)) {}

  PamClient::Channel::~Channel() {
    for (const auto& retired : m_retired) {
      ::close(retired.pidFd);
    }
  }

  void PamClient::Channel::addRetiredFds(std::vector<pollfd>& fds) const {
    for (const auto& retired : m_retired) {
      fds.push_back({.fd = retired.pidFd, .events = POLLIN});
    }
  }

  void PamClient::Channel::reapRetired() {
    std::erase_if(m_retired, [](const Retired& retired) {
      int status;
      if (waitFor(retired.child, status, WNOHANG) == 0) {
        return false;
      }
      ::close(retired.pidFd);
      return true;
    });
  }

  bool PamClient::Channel::start(const char* option) {
    int sockets[2];
    if (m_socket >= 0 || ::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) < 0) {
      return false;
    }
    m_socket = sockets[0];
    m_scan = option != nullptr;
    const int enabled = 1;
    if (::setsockopt(m_socket, SOL_SOCKET, SO_PASSCRED, &enabled, sizeof(enabled)) == 0) {
      m_child = launchHelper(sockets[1], option);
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

  bool PamClient::Channel::login(std::string_view username, std::string_view session) {
    const auto* path = loginSocket();
    if (m_socket >= 0 || !path || username.empty() || session.empty()) {
      return false;
    }
    sockaddr_un address{.sun_family = AF_UNIX};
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

  bool PamClient::Channel::requestFace() {
    if (m_session.empty() || m_state == State::Starting) {
      return false;
    }
    // Only send while PAM awaits an answer. The manager checks for unsolicited
    // packets between prompts, including immediately after account selection.
    m_facePending = m_state != State::Question;
    return m_facePending || pam::sendFrame(m_socket, pam::Kind::StartFace, {});
  }

  void PamClient::Channel::cancel() {
    m_facePending = false;
    m_session.clear();
    if (m_socket >= 0) {
      ::close(std::exchange(m_socket, -1));
    }
    const bool verifying = std::exchange(m_verifying, false);
    if (m_child > 0) {
      const pid_t child = std::exchange(m_child, -1);
      if (m_scan) {
        // A camera subprocess may still own the device when its helper exits.
        ::kill(-child, SIGKILL);
      }
      int status;
      if (waitFor(child, status, WNOHANG) == 0) {
        if (verifying) {
          // Killing it would skip PAM's failure delay (greeter-auth). It sees the
          // closed socket and exits once pam_authenticate returns.
          m_retired.push_back({.child = child, .pidFd = std::exchange(m_pidFd, -1)});
        }
        // The freshly spawned, unreaped child is ours even if pidfd_open failed.
        else if (m_pidFd < 0 || (::pidfd_send_signal(m_pidFd, SIGKILL, nullptr, 0) < 0 && errno != ESRCH)) {
          ::kill(child, SIGKILL);
        }
        if (!verifying) {
          waitFor(child, status, 0);
        }
      }
    }
    if (m_pidFd >= 0) {
      ::close(std::exchange(m_pidFd, -1));
    }
  }

  void PamClient::Channel::activity() {
    if (m_socket >= 0 && m_state == State::Question) {
      const auto now = bootMs();
      if (now >= 0 && now < m_deadline) {
        m_deadline = now + kTimeoutMs;
      }
    }
  }

  bool PamClient::Channel::answer(std::string_view value) {
    const auto now = bootMs();
    if (m_socket < 0
        || m_state != State::Question
        || now < 0
        || now >= m_deadline
        // A login scan can post status while the password is being typed. The unlock
        // helper has a separate channel and must still wait for every answer.
        || (m_session.empty() && !pam::awaitingPeer(m_socket))
        || !pam::sendFrame(m_socket, pam::Kind::Answer, value)) {
      cancel();
      return false;
    }
    m_verifying = m_child > 0;
    m_state = State::Messages;
    m_deadline = now + kTimeoutMs;
    return true;
  }

  int PamClient::Channel::pollTimeoutMs() const {
    if (m_socket < 0) {
      return -1;
    }
    const auto now = bootMs();
    return now < 0 || now >= m_deadline ? 0 : static_cast<int>(m_deadline - now);
  }

  void PamClient::Channel::addPollFds(std::vector<pollfd>& fds) {
    if (m_socket >= 0) {
      fds.push_back({.fd = m_state == State::Exit ? m_pidFd : m_socket, .events = POLLIN});
    }
  }

  void PamClient::Channel::finish(Message result) {
    cancel();
    m_conversation(result, {});
  }

  void PamClient::Channel::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (m_socket < 0) {
      return;
    }
    const auto now = bootMs();
    if (now < 0 || now >= m_deadline) {
      // Only an unanswered question can expire quietly. Discard late
      // verification results even when the helper has already replied (greeter-auth).
      return finish(now >= 0 && question() ? Message::Expired : Message::Failed);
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
    if (read != pam::Read::Packet || (m_state != State::Messages && m_state != State::Question)) {
      return finish(Message::Failed);
    }
    if (frame.kind() == pam::Kind::ScanInfo || frame.kind() == pam::Kind::ScanError) {
      return m_conversation(frame.kind() == pam::Kind::ScanInfo ? Message::ScanInfo : Message::ScanError, frame.text());
    }
    if (frame.kind() == pam::Kind::ScanStopped && !m_session.empty() && frame.text().empty()) {
      return m_conversation(Message::ScanInfo, {});
    }
    if (frame.kind() == pam::Kind::FaceInfo || frame.kind() == pam::Kind::FaceError) {
      return m_conversation(frame.kind() == pam::Kind::FaceInfo ? Message::FaceInfo : Message::FaceError, frame.text());
    }
    if (frame.kind() == pam::Kind::FaceStopped && !m_session.empty() && frame.text().empty()) {
      return m_conversation(Message::FaceInfo, {});
    }
    if (m_state == State::Question && frame.kind() != pam::Kind::ScanReady) {
      return finish(Message::Failed);
    }
    m_deadline = now + kTimeoutMs;
    switch (frame.kind()) {
    case pam::Kind::Secret:
    case pam::Kind::Visible:
      m_state = State::Question;
      if (m_facePending && !requestFace()) {
        return finish(Message::Failed);
      }
      return m_conversation(frame.kind() == pam::Kind::Secret ? Message::Secret : Message::Visible, frame.text());
    case pam::Kind::Info:
      return m_conversation(Message::Info, frame.text());
    case pam::Kind::Error:
      return m_conversation(Message::Error, frame.text());
    case pam::Kind::ScanReady:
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
    case pam::Kind::ScanInfo:
    case pam::Kind::ScanError:
    case pam::Kind::ScanStopped:
    case pam::Kind::StartFace:
    case pam::Kind::FaceInfo:
    case pam::Kind::FaceError:
    case pam::Kind::FaceStopped:
    case pam::Kind::Account:
    case pam::Kind::Session:
    case pam::Kind::Answer:
      return finish(Message::Failed);
    case pam::Kind::Result:
      m_verifying = false;
      if (m_child < 0 || frame.text() != pam::kSuccess) {
        return finish(Message::Failed);
      }
      m_state = State::Exit;
      return;
    }
  }
} // namespace greeter
