#include "auth/pam_client.h"
#include "auth/pam_protocol.h"
#include "auth/policy.h"
#include "prompt/login_password.h"
#include "tests/test_check.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/un.h>
#include <sys/wait.h>

namespace {
  using namespace greeter;
  namespace fs = std::filesystem;
  time_t elapsed = 0;
  time_t suspended = 0;

  struct Event {
    Message kind;
    std::string text;
  };

  struct Fixture {
    std::deque<Event> events;
    PamClient client{[this](Message kind, std::string_view text) { events.emplace_back(kind, std::string(text)); }};

    std::vector<pollfd> ready() {
      std::vector<pollfd> fds;
      client.addPollFds(fds);
      TEST_CHECK(!fds.empty());
      TEST_CHECK(::poll(fds.data(), fds.size(), 3000) > 0);
      return fds;
    }

    Event next() {
      while (events.empty()) {
        client.dispatch(ready(), 0);
      }
      auto event = events.front();
      events.pop_front();
      return event;
    }

    void expect(Message kind, std::string_view text = {}) {
      const auto event = next();
      TEST_CHECK(event.kind == kind);
      TEST_CHECK(event.text == text);
    }

    static void policy(const char* service, std::string_view mode) {
      std::ofstream config(service);
      const auto module = (fs::current_path() / "test.so").string();
      config
          << "auth required "
          << module
          << ' '
          << mode
          << '\n'
          << "account required "
          << module
          << ' '
          << mode
          << '\n';
      config.close();
      TEST_CHECK(config.good());
    }

    void start(std::string_view mode) {
      policy("pollen-test", mode);
      TEST_CHECK(client.start());
      TEST_CHECK(events.empty());
      expect(Message::Info, mode);
    }

    void idle() {
      std::vector<pollfd> fds;
      client.addPollFds(fds);
      TEST_CHECK(fds.empty());
      TEST_CHECK(client.pollTimeoutMs() == -1);
      client.dispatch(fds, 0);
      TEST_CHECK(events.empty());
      siginfo_t info{};
      TEST_CHECK(::waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT) == -1 && errno == ECHILD);
    }

    // An answered helper is left to finish on its own. Drive the client's poll loop until it
    // has collected every helper, then expect nothing else.
    void settle() {
      std::vector<pollfd> fds;
      for (client.addPollFds(fds); !fds.empty(); fds.clear(), client.addPollFds(fds)) {
        TEST_CHECK(::poll(fds.data(), fds.size(), 3000) > 0);
        client.dispatch(fds, 0);
        TEST_CHECK(events.empty());
      }
      idle();
    }

    void batch(std::string_view code, Message result) {
      start("batch");
      expect(Message::Secret, "Password");
      TEST_CHECK(client.answer("first"));
      expect(Message::Error, "Use a new code");
      expect(Message::Visible, "Device");
      TEST_CHECK(client.answer("key"));
      expect(Message::Secret, "Code");
      TEST_CHECK(client.answer(code));
      expect(result);
      idle();
    }
  };

  void loginPassword() {
    LoginPassword password;
    TEST_CHECK(password.expired());
    password.edited();
    elapsed += 45;
    TEST_CHECK(!password.expired());
    password.edited();
    elapsed += 30;
    TEST_CHECK(!password.expired());
    elapsed += 31;
    TEST_CHECK(password.expired());
    password.edited();
    suspended += 1;
    TEST_CHECK(password.expired());

    TEST_CHECK(LoginPassword::matches(Message::Secret, "Password: ", "Password"));
    TEST_CHECK(LoginPassword::matches(Message::Secret, "Password", "Passwort"));
    TEST_CHECK(LoginPassword::matches(Message::Secret, "Passwort:", "Passwort"));
    TEST_CHECK(!LoginPassword::matches(Message::Visible, "Password:", "Password"));
    for (const auto* prompt : {"", "PIN:", "New password:", "Password: OTP", "Password:\xff"}) {
      TEST_CHECK(!LoginPassword::matches(Message::Secret, prompt, "Password"));
    }
  }

  void loginSocket() {
    Fixture f;
    TEST_CHECK(::unsetenv(pam::kLoginSocket) == 0);
    TEST_CHECK(!PamClient::loginSocket());
    TEST_CHECK(!f.client.login("user", "pollen"));
    const std::string tooLong(sizeof(sockaddr_un::sun_path), '/');
    for (const char* path : {"", "relative", tooLong.c_str()}) {
      TEST_CHECK(::setenv(pam::kLoginSocket, path, 1) == 0);
      TEST_CHECK(!PamClient::loginSocket());
      TEST_CHECK(!f.client.login("user", "pollen"));
    }
    const auto path = fs::current_path() / "socket";
    TEST_CHECK(::setenv(pam::kLoginSocket, path.c_str(), 1) == 0);
    TEST_CHECK(PamClient::loginSocket() && path == PamClient::loginSocket());
    TEST_CHECK(!f.client.login("user", "pollen"));
    f.idle();
    TEST_CHECK(::unsetenv(pam::kLoginSocket) == 0);
  }

  void faceLogin() {
    using pam::Kind;
    Fixture f;
    const auto path = fs::current_path() / "manager";
    sockaddr_un address{.sun_family = AF_UNIX};
    TEST_CHECK(path.string().size() < sizeof(address.sun_path));
    std::memcpy(address.sun_path, path.c_str(), path.string().size() + 1);
    const int server = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    TEST_CHECK(server >= 0);
    TEST_CHECK(::bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    TEST_CHECK(::listen(server, 1) == 0);
    TEST_CHECK(::setenv(pam::kLoginSocket, path.c_str(), 1) == 0);
    for (const bool selected : {false, true}) {
      TEST_CHECK(f.client.login("user", "pollen"));
      const int peer = ::accept4(server, nullptr, nullptr, SOCK_CLOEXEC);
      TEST_CHECK(peer >= 0);
      pam::Frame frame;
      const auto expect = [&](Kind kind, std::string_view text) {
        TEST_CHECK(frame.receive(peer) == pam::Read::Packet && frame.kind() == kind && frame.text() == text);
      };
      expect(Kind::Account, "user");
      if (selected) {
        // Account selection can precede the initial PAM question.
        TEST_CHECK(f.client.startFace());
      }
      TEST_CHECK(pam::awaitingPeer(peer));
      TEST_CHECK(pam::sendFrame(peer, Kind::Secret, "Password"));
      f.expect(Message::Secret, "Password");
      if (!selected) {
        TEST_CHECK(pam::awaitingPeer(peer));
        TEST_CHECK(f.client.startFace());
      }
      expect(Kind::StartFace, {});
      TEST_CHECK(!f.client.startFace());
      TEST_CHECK(pam::sendFrame(peer, Kind::FaceInfo, "Looking"));
      TEST_CHECK(pam::sendFrame(peer, Kind::ScanInfo, "Fingerprint"));
      f.expect(Message::FaceInfo, "Looking");
      f.expect(Message::ScanInfo, "Fingerprint");
      if (selected) {
        TEST_CHECK(pam::sendFrame(peer, Kind::ScanReady, {}));
        f.client.dispatch(f.ready(), 0);
        TEST_CHECK(f.client.starting());
        expect(Kind::Session, "pollen");
        TEST_CHECK(pam::sendFrame(peer, Kind::Result, pam::kSuccess));
        f.expect(Message::Success);
      } else {
        TEST_CHECK(pam::sendFrame(peer, Kind::FaceError, "No match"));
        TEST_CHECK(pam::sendFrame(peer, Kind::FaceStopped, {}));
        f.expect(Message::FaceError, "No match");
        f.expect(Message::FaceInfo);
        TEST_CHECK(!f.client.startFace());
        TEST_CHECK(f.client.answer("first"));
        expect(Kind::Answer, "first");
        TEST_CHECK(pam::sendFrame(peer, Kind::ScanReady, {}));
        const auto queued = f.ready();
        f.client.cancel();
        f.client.dispatch(queued, 0);
      }
      f.idle();
      ::close(peer);
    }
    // Let a fingerprint attempt time out at boot without waking the camera.
    TEST_CHECK(f.client.login("user", "pollen"));
    const int peer = ::accept4(server, nullptr, nullptr, SOCK_CLOEXEC);
    TEST_CHECK(peer >= 0);
    pam::Frame account;
    TEST_CHECK(account.receive(peer) == pam::Read::Packet && account.kind() == Kind::Account);
    TEST_CHECK(pam::sendFrame(peer, Kind::Secret, "Password"));
    f.expect(Message::Secret, "Password");
    elapsed += 61;
    TEST_CHECK(!f.client.startFace());
    f.client.dispatch({}, 0);
    f.expect(Message::Expired);
    TEST_CHECK(account.receive(peer) == pam::Read::Closed);
    f.idle();
    ::close(peer);
    ::close(server);
    TEST_CHECK(::unsetenv(pam::kLoginSocket) == 0);
  }

  void cancellation() {
    Fixture f;
    f.start("permit");
    auto queued = f.ready();
    f.client.cancel();
    f.client.dispatch(queued, 0);
    f.idle();

    f.start("batch");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(f.client.answer("first"));
    f.expect(Message::Error, "Use a new code");
    f.expect(Message::Visible, "Device");
    f.client.cancel();
    f.settle();
    f.batch("second", Message::Success);

    bool called = false;
    {
      PamClient client([&](Message, std::string_view) { called = true; });
      TEST_CHECK(client.start());
    }
    TEST_CHECK(!called);
    f.idle();
  }

  // Cancelling right after an answer must not let the next attempt skip PAM's failure delay.
  void failureDelay() {
    Fixture f;
    f.start("delayed");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(f.client.answer("guess"));
    f.client.cancel();
    const auto cancelled = std::chrono::steady_clock::now();
    f.start("delayed");
    // PAM varies the requested second by up to half.
    TEST_CHECK(std::chrono::steady_clock::now() - cancelled >= std::chrono::milliseconds(400));
    f.client.cancel();
    f.settle();
  }

  // Messages sent while PAM verifies must not lift the helper's time limit.
  void verificationLimit() {
    Fixture f;
    f.start("status");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(f.client.answer("guess"));
    f.expect(Message::Info, "Working");
    f.expect(Message::Error, "Still working");
    // The module succeeds only if the limit is still armed.
    f.expect(Message::Success);
    f.idle();
  }

  // An abandoned helper is reaped when it exits, with or without another attempt.
  void abandonedHelper() {
    Fixture f;
    f.start("delayed");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(f.client.answer("guess"));
    f.client.cancel();
    f.settle();

    f.start("delayed");
    f.expect(Message::Secret, "Password");
    std::vector<pollfd> fds;
    f.client.addPollFds(fds);
    const auto live = fds.size();
    TEST_CHECK(f.client.answer("guess"));
    f.client.cancel();
    f.start("delayed");
    f.expect(Message::Secret, "Password");
    // Only the new attempt may remain, and nothing may be left unreaped.
    for (fds.clear(), f.client.addPollFds(fds); fds.size() > live; fds.clear(), f.client.addPollFds(fds)) {
      // Abandoned helpers come last.
      TEST_CHECK(::poll(&fds.back(), 1, 3000) > 0);
      f.client.dispatch(fds, 0);
      TEST_CHECK(f.events.empty());
    }
    siginfo_t info{};
    TEST_CHECK(::waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == 0);
    f.client.cancel();
    f.idle();
  }

  void inactivity() {
    Fixture f;
    f.start("batch");
    f.expect(Message::Secret, "Password");
    elapsed += 45;
    f.client.activity();
    elapsed += 30;
    f.client.dispatch({}, 0);
    TEST_CHECK(f.events.empty());
    elapsed += 31;
    f.client.activity();
    f.client.dispatch({}, 0);
    f.expect(Message::Expired);
    f.idle();

    // Suspending while the password field is open also abandons the question.
    f.start("batch");
    f.expect(Message::Secret, "Password");
    suspended += 2;
    f.client.dispatch({}, 0);
    f.expect(Message::Expired);
    f.idle();

    // The restarted conversation must still report a real rejection.
    f.batch("wrong", Message::Failed);
    f.start("batch");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(f.client.answer("first"));
    f.expect(Message::Error, "Use a new code");
    f.expect(Message::Visible, "Device");
    elapsed += 61;
    f.client.dispatch({}, 0);
    f.expect(Message::Expired);
    f.settle();

    f.start("permit");
    const auto queued = f.ready();
    elapsed += 61;
    f.client.dispatch(queued, 0);
    f.expect(Message::Failed);
    f.idle();
    // A verification result queued before a short suspend must not unlock after resume.
    f.start("permit");
    const auto pending = f.ready();
    suspended += 2;
    f.client.dispatch(pending, 0);
    f.expect(Message::Failed);
    f.idle();
    f.batch("second", Message::Success);
  }

  void faceUnlock() {
    Fixture f;
    TEST_CHECK(!f.client.startFace());
    const auto prompt = [&] {
      f.start("batch");
      f.expect(Message::Secret, "Password");
      TEST_CHECK(f.client.startFace());
      TEST_CHECK(!f.client.startFace());
    };

    // Missing or unsafe policies must never reach PAM's fallback service.
    Fixture::policy("other", "permit");
    prompt();
    f.expect(Message::FaceInfo);
    f.client.cancel();
    Fixture::policy(pam::kUnlockFace, "permit");
    TEST_CHECK(::chmod(pam::kUnlockFace, 0666) == 0);
    prompt();
    f.expect(Message::FaceInfo);
    f.client.cancel();
    TEST_CHECK(::chmod(pam::kUnlockFace, 0644) == 0);

    // A scan cannot consume an answer, switch accounts or replace account checks.
    for (const char* mode : {"deny", "batch", "account-deny", "identity", "crash", "success-crash"}) {
      Fixture::policy(pam::kUnlockFace, mode);
      prompt();
      f.expect(Message::FaceInfo, mode);
      f.expect(Message::FaceInfo);
      TEST_CHECK(!f.client.startFace());
      TEST_CHECK(f.client.answer("first"));
      f.expect(Message::Error, "Use a new code");
      f.expect(Message::Visible, "Device");
      f.client.cancel();
      f.settle();
    }

    Fixture::policy(pam::kUnlockFace, "permit");
    prompt();
    f.expect(Message::FaceInfo, "permit");
    const auto queued = f.ready();
    f.client.cancel();
    f.client.dispatch(queued, 0);
    f.idle();

    // Typing extends the password question, never the reader's deadline.
    prompt();
    f.expect(Message::FaceInfo, "permit");
    const auto late = f.ready();
    elapsed += 45;
    f.client.activity();
    elapsed += 16;
    f.client.dispatch(late, 0);
    f.expect(Message::FaceInfo);
    TEST_CHECK(!f.client.startFace());
    TEST_CHECK(f.client.answer("first"));
    f.expect(Message::Error, "Use a new code");
    f.expect(Message::Visible, "Device");
    f.client.cancel();
    f.settle();

    pam::AttemptClock clock;
    prompt();
    f.expect(Message::FaceInfo, "permit");
    const auto beforeSleep = f.ready();
    TEST_CHECK(!clock.consumeResume());
    suspended += 1;
    f.client.dispatch(beforeSleep, 0);
    f.expect(Message::Expired);
    TEST_CHECK(clock.consumeResume() && !clock.consumeResume());
    f.idle();
    prompt();
    f.expect(Message::FaceInfo, "permit");
    f.expect(Message::Success);
    f.idle();
  }

  void parallelReaders() {
    Fixture f;
    Fixture::policy("pollen-test", "batch");
    Fixture::policy(pam::kUnlockFingerprint, "scanning");
    for (const char* mode : {"permit", "scanning"}) {
      Fixture::policy(pam::kUnlockFace, mode);
      TEST_CHECK(f.client.start(true));
      // The reader and the interactive helper can post their prompts in either order.
      bool password = false, fingerprint = false;
      while (!password || !fingerprint) {
        const auto event = f.next();
        if (event.kind == Message::Secret) {
          password = true;
        } else if (event.kind == Message::ScanInfo) {
          TEST_CHECK(event.text == "scanning");
          fingerprint = true;
        } else {
          TEST_CHECK(event.kind == Message::Info && event.text == "batch");
        }
      }
      TEST_CHECK(f.client.startFace());
      f.expect(Message::FaceInfo, mode);
      if (std::string_view(mode) == "scanning") {
        TEST_CHECK(f.client.answer("first"));
        f.expect(Message::Error, "Use a new code");
        f.expect(Message::Visible, "Device");
        TEST_CHECK(f.client.answer("key"));
        f.expect(Message::Secret, "Code");
        TEST_CHECK(f.client.answer("second"));
      }
      f.expect(Message::Success);
      f.idle();
    }
  }

  void noSecretOutput() {
    int pipe[2];
    TEST_CHECK(::pipe2(pipe, O_CLOEXEC | O_NONBLOCK) == 0);
    const int out = ::dup(STDOUT_FILENO);
    const int err = ::dup(STDERR_FILENO);
    TEST_CHECK(out >= 0 && err >= 0);
    TEST_CHECK(::dup2(pipe[1], STDOUT_FILENO) >= 0 && ::dup2(pipe[1], STDERR_FILENO) >= 0);
    ::close(pipe[1]);
    constexpr std::string_view marker = "private-test-response";
    Fixture f;
    f.batch(marker, Message::Failed);
    std::fflush(nullptr);
    TEST_CHECK(::dup2(out, STDOUT_FILENO) >= 0 && ::dup2(err, STDERR_FILENO) >= 0);
    ::close(out);
    ::close(err);

    std::string output;
    char buffer[512];
    for (;;) {
      const ssize_t count = ::read(pipe[0], buffer, sizeof(buffer));
      TEST_CHECK(count >= 0);
      if (count == 0) {
        break;
      }
      output.append(buffer, static_cast<std::size_t>(count));
    }
    ::close(pipe[0]);
    TEST_CHECK(!output.contains(marker));
  }

  void invalidAnswers() {
    Fixture f;
    f.start("batch");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(!f.client.answer(std::string_view("x\0y", 3)));
    f.idle();
    f.start("batch");
    f.expect(Message::Secret, "Password");
    TEST_CHECK(!f.client.answer(std::string(pam::kMaxPayload + 1, 'a')));
    f.idle();

    // A peer can bypass sendFrame. Check the actual receiving side for truncation and embedded NUL.
    int sockets[2];
    TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
    for (const auto& payload : {std::string("x\0y", 3), std::string(pam::kMaxPayload + 1, 'a')}) {
      pam::Header header{
          pam::kVersion, pam::Kind::Answer, static_cast<std::uint32_t>(std::min(payload.size(), pam::kMaxPayload))
      };
      iovec parts[]{{&header, sizeof(header)}, {const_cast<char*>(payload.data()), payload.size()}};
      msghdr message{.msg_iov = parts, .msg_iovlen = 2};
      TEST_CHECK(::sendmsg(sockets[0], &message, MSG_NOSIGNAL) > 0);
      pam::Frame frame;
      TEST_CHECK(frame.receive(sockets[1]) == pam::Read::Invalid);
    }
    ::close(sockets[0]);
    ::close(sockets[1]);
  }
} // namespace

// The disposable login server is in this test process. Other peers retain their real credentials.
extern "C" int __real_getsockopt(int fd, int level, int name, void* value, socklen_t* size);
extern "C" int __wrap_getsockopt(int fd, int level, int name, void* value, socklen_t* size) {
  const int rc = __real_getsockopt(fd, level, name, value, size);
  if (rc == 0 && level == SOL_SOCKET && name == SO_PEERCRED && *size == sizeof(ucred)) {
    auto* peer = static_cast<ucred*>(value);
    if (peer->pid == ::getpid()) {
      peer->uid = 0;
    }
  }
  return rc;
}

extern "C" int __real_clock_gettime(clockid_t clock, timespec* time);
extern "C" int __wrap_clock_gettime(clockid_t clock, timespec* time) {
  const int rc = __real_clock_gettime(clock, time);
  if (rc == 0 && (clock == CLOCK_BOOTTIME || clock == CLOCK_MONOTONIC)) {
    time->tv_sec += elapsed + (clock == CLOCK_BOOTTIME ? suspended : 0);
  }
  return rc;
}

int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  const auto module = fs::absolute(argv[1]);
  char directory[] = "/tmp/pollen-auth-XXXXXX";
  TEST_CHECK(::mkdtemp(directory));
  fs::current_path(directory);
  fs::create_symlink(module, "test.so");
  sigset_t mask;
  ::sigemptyset(&mask);
  ::sigaddset(&mask, SIGTERM);
  TEST_CHECK(::sigprocmask(SIG_BLOCK, &mask, nullptr) == 0);

  loginPassword();
  loginSocket();
  faceLogin();
  Fixture f;
  f.batch("second", Message::Success);
  f.batch("first", Message::Failed);
  noSecretOutput();
  for (const auto* mode :
       {"deny", "account-deny", "expired", "change", "identity", "invalid-conversation", "eof", "crash", "forged",
        "bad-version", "bad-length", "bad-status", "duplicate", "success-failure", "success-crash"}) {
    f.start(mode);
    f.expect(Message::Failed);
    f.idle();
  }
  f.start("without-answer");
  f.expect(Message::Secret, "Question");
  f.expect(Message::Failed);
  f.idle();
  cancellation();
  failureDelay();
  verificationLimit();
  abandonedHelper();
  inactivity();
  faceUnlock();
  parallelReaders();
  invalidAnswers();
  fs::current_path("/tmp");
  fs::remove_all(directory);
}
