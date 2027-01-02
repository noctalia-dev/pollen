#include "auth/pam_protocol.h"
#include "manager/authorization.h"
#include "manager/session.h"
#include "test_check.h"

#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
  using namespace greeter;
  using manager::Method;
  using manager::PamSession;
  namespace fs = std::filesystem;
  const manager::Identity user{.name = "test-account", .uid = 1000, .gid = 1000};
  const Session session{.env = {"XDG_SESSION_TYPE=wayland"}};

  void policy(const char* mode, const char* setup = "allow") {
    std::ofstream(manager::kLogin)
        << "auth required "
        << fs::absolute("module.so").string()
        << " "
        << mode
        << '\n'
        << "account required "
        << fs::absolute("module.so").string()
        << " "
        << mode
        << '\n'
        << "session required "
        << fs::absolute("module.so").string()
        << " "
        << setup
        << '\n';
  }

  struct Login {
    int vt = 1;
    Method method = Method::Interactive;
    std::string_view keyring = "system";
  };

  void checkSession(const char* mode, bool accepted, bool opened, std::string_view expected, Login options = {}) {
    const auto [vt, method, keyring] = options;
    std::ofstream("events").close();
    int sockets[2];
    TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
    {
      PamSession login(method, sockets[0], -1, keyring);
      TEST_CHECK(login.authorize(user, "tty" + std::to_string(vt), ".") == accepted);
      TEST_CHECK(login.open(session, vt) == opened);
      TEST_CHECK(!login.open(session, vt));
      if (accepted) {
        pam::Frame info;
        TEST_CHECK(info.receive(sockets[1]) == pam::Read::Packet);
        const auto kind = method == Method::Face ? pam::Kind::FaceInfo
            : method == Method::Fingerprint      ? pam::Kind::ScanInfo
                                                 : pam::Kind::Info;
        TEST_CHECK(info.kind() == kind && info.text() == mode);
      }
    }
    ::close(sockets[0]);
    ::close(sockets[1]);
    std::string events;
    std::ifstream("events") >> events;
    TEST_CHECK(events == expected);
  }

  void requiredPolicies() {
    const auto unavailable = [](uid_t owner = ::getuid()) -> std::string_view {
      const auto* name = manager::unavailablePolicy(".", owner);
      return name ? name : "";
    };
    TEST_CHECK(unavailable() == manager::kGreeter);
    policy("permit");
    fs::rename(manager::kLogin, manager::kGreeter);
    TEST_CHECK(unavailable() == manager::kLogin);
    std::ofstream(manager::kLogin).close();
    TEST_CHECK(unavailable() == manager::kLogin);
    policy("permit");
    TEST_CHECK(unavailable().empty());
    TEST_CHECK(unavailable(::getuid() == 0 ? 1 : 0) == manager::kGreeter);
    TEST_CHECK(::chmod(manager::kGreeter, 0666) == 0);
    TEST_CHECK(unavailable() == manager::kGreeter);
    fs::remove(manager::kGreeter);
    fs::create_directory(manager::kGreeter);
    TEST_CHECK(unavailable() == manager::kGreeter);
    fs::remove(manager::kGreeter);
  }

  void scanPolicy(Method role, const char* service) {
    // The existing "other" service in this fixture would allow a missing policy.
    checkSession("permit", false, false, "", {.method = role});
    for (const auto* mode :
         {"batch", "deny", "account-deny", "change", "expired", "identity", "invalid-conversation"}) {
      policy(mode);
      fs::rename(manager::kLogin, service);
      checkSession(mode, false, false, "", {.method = role});
    }
    policy("permit");
    fs::rename(manager::kLogin, service);
    TEST_CHECK(::chmod(service, 0666) == 0);
    checkSession("permit", false, false, "", {.method = role});
    TEST_CHECK(::chmod(service, 0600) == 0);
    checkSession("permit", true, true, "+OC-", {.method = role});
  }

  void keyrings(const fs::path& selector, const fs::path& policyFile) {
    // Exercise the shipped PAM jumps and includes with stand-ins for every system module.
    policy("permit");
    fs::rename(manager::kLogin, "system-login");
    std::ifstream input(policyFile);
    TEST_CHECK(input);
    {
      std::ofstream login(manager::kLogin);
      for (std::string line; std::getline(input, line);) {
        if (line.contains("pam_keyinit.so")) {
          continue;
        }
        const auto replace = [&](std::string_view module, const std::string& path) {
          if (const auto offset = line.find(module); offset != std::string::npos) {
            line.replace(offset, module.size(), path);
          }
        };
        replace("pam_pollen_keyring.so", selector.string());
        const auto provider = fs::absolute("provider.so").string() + " keyring-";
        replace("pam_gnome_keyring.so", provider + "gnome");
        replace("pam_kwallet5.so", provider + "kwallet");
        replace("pam_oo7.so", provider + "oo7");
        login << line << '\n';
      }
    }
    // No provider installed. Even an explicit choice must leave a successful login usable.
    checkSession("permit", true, true, "+OC-", {.keyring = "kwallet"});
    fs::create_symlink("module.so", "provider.so");
    checkSession("permit", true, true, "g++OgCC--");
    checkSession("permit", true, true, "+OC-", {.keyring = "none"});
    checkSession("permit", true, true, "g++OgCC--", {.keyring = "gnome"});
    checkSession("permit", true, true, "k++OkCC--", {.keyring = "kwallet"});
    checkSession("permit", true, true, "o++OoCC--", {.keyring = "oo7"});
    for (const auto method : {Method::Fingerprint, Method::Face}) {
      const auto* service = method == Method::Fingerprint ? pam::kLoginFingerprint : pam::kLoginFace;
      fs::copy_file(manager::kLogin, service, fs::copy_options::overwrite_existing);
      checkSession("permit", true, true, "+OC-", {.method = method, .keyring = "gnome"});
    }
    fs::rename(manager::kLogin, "keyrings");
    policy("deny");
    fs::rename(manager::kLogin, "system-login");
    fs::rename("keyrings", manager::kLogin);
    checkSession("deny", false, false, "k", {.keyring = "kwallet"});
  }

  struct Pair {
    int fd[2];
    Pair() { TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fd) == 0); }
    ~Pair() {
      ::close(fd[0]);
      ::close(fd[1]);
    }
    void complete(manager::Control message = manager::Control::Authenticated) const {
      TEST_CHECK(::send(fd[1], &message, sizeof(message), MSG_NOSIGNAL) == sizeof(message));
    }
  };

  void competingResults() {
    Pair primary, scan, face, client, screen;
    int starts = 0;
    const auto select = [&] {
      return manager::awaitAuthentication(primary.fd[0], scan.fd[0], client.fd[0], -1, screen.fd[0], [&] {
        ++starts;
        return face.fd[0];
      });
    };
    scan.complete();
    TEST_CHECK(select() == Method::Fingerprint);
    primary.complete();
    TEST_CHECK(select() == Method::Interactive);
    TEST_CHECK(starts == 0);

    primary.complete(manager::Control::StartFace);
    face.complete();
    TEST_CHECK(select() == Method::Face);
    TEST_CHECK(starts == 1);

    // Both readers can finish while the same password question is active.
    primary.complete(manager::Control::StartFace);
    primary.complete();
    face.complete();
    TEST_CHECK(select() == Method::Interactive);
    TEST_CHECK(starts == 2);

    // Both results are queued before poll. Only the selected worker gets a grant.
    scan.complete();
    primary.complete();
    TEST_CHECK(select() == Method::Interactive);
    // A disconnected greeter also wins over a late success.
    TEST_CHECK(::shutdown(client.fd[1], SHUT_RDWR) == 0);
    TEST_CHECK(!select());

    Pair other;
    screen.complete();
    TEST_CHECK(!manager::awaitAuthentication(primary.fd[0], scan.fd[0], other.fd[0], -1, screen.fd[0], {}));

    Pair malformed;
    malformed.complete(manager::Control::Launch);
    TEST_CHECK(!manager::awaitAuthentication(malformed.fd[0], -1, other.fd[0], -1, -1, {}));
  }

  void failedScans() {
    Pair primary, fingerprint, face, client;
    primary.complete(manager::Control::StartFace);
    // Both readers stop without a result. The foreground worker must remain usable.
    TEST_CHECK(::shutdown(fingerprint.fd[1], SHUT_RDWR) == 0);
    TEST_CHECK(::shutdown(face.fd[1], SHUT_RDWR) == 0);
    const auto child = ::fork();
    TEST_CHECK(child >= 0);
    if (child == 0) {
      pam::Frame status;
      for (const auto kind : {pam::Kind::ScanStopped, pam::Kind::FaceStopped}) {
        TEST_CHECK(status.receive(client.fd[1]) == pam::Read::Packet && status.kind() == kind && status.text().empty());
      }
      primary.complete();
      ::_exit(0);
    }
    TEST_CHECK(
        manager::awaitAuthentication(primary.fd[0], fingerprint.fd[0], client.fd[0], -1, -1, [&] { return face.fd[0]; })
        == Method::Interactive
    );
    int status;
    TEST_CHECK(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  }

  void passwordDuringScan() {
    policy("batch");
    Pair primary, face, client;
    const auto child = ::fork();
    TEST_CHECK(child >= 0);
    if (child == 0) {
      PamSession login(Method::Interactive, client.fd[0], primary.fd[1]);
      TEST_CHECK(login.authorize(user, "tty1", "."));
      primary.complete();
      ::_exit(0);
    }

    pam::Frame frame;
    const auto expect = [&](pam::Kind kind, std::string_view text) {
      TEST_CHECK(frame.receive(client.fd[1]) == pam::Read::Packet && frame.kind() == kind && frame.text() == text);
    };
    expect(pam::Kind::Info, "batch");
    expect(pam::Kind::Secret, "Password");
    TEST_CHECK(pam::awaitingPeer(primary.fd[0]));
    TEST_CHECK(pam::sendFrame(client.fd[1], pam::Kind::StartFace, {}));
    const auto selected = manager::awaitAuthentication(primary.fd[0], -1, client.fd[0], -1, -1, [&] {
      // The reader is still busy. The original password question and subsequent
      // prompts belong to the same interactive transaction.
      TEST_CHECK(pam::sendFrame(client.fd[1], pam::Kind::Answer, "first"));
      expect(pam::Kind::Error, "Use a new code");
      expect(pam::Kind::Visible, "Device");
      TEST_CHECK(pam::sendFrame(client.fd[1], pam::Kind::Answer, "key"));
      expect(pam::Kind::Secret, "Code");
      TEST_CHECK(pam::sendFrame(client.fd[1], pam::Kind::Answer, "second"));
      return face.fd[0];
    });
    TEST_CHECK(selected == Method::Interactive);
    int status;
    TEST_CHECK(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  }
} // namespace

int main(int argc, char** argv) {
  TEST_CHECK(argc == 4);
  const auto selector = fs::absolute(argv[2]);
  const auto policyFile = fs::absolute(argv[3]);
  const auto module = fs::absolute(argv[1]);
  char directory[] = "/tmp/pollen-manager-XXXXXX";
  TEST_CHECK(::mkdtemp(directory));
  fs::current_path(directory);
  fs::create_symlink(module, "module.so");

  TEST_CHECK(!manager::identity("root"));
  TEST_CHECK(!manager::identity("../account"));
  TEST_CHECK(!manager::identity("user\nname"));
  TEST_CHECK(!manager::identity(std::string_view{"user\0other", 10}));
  TEST_CHECK(manager::unknownAccount("pollen-no-such-account"));
  TEST_CHECK(!manager::unknownAccount("root"));
  TEST_CHECK(!manager::unknownAccount("../account"));

  requiredPolicies();
  // Even a permissive fallback must not authorize a missing or writable login policy.
  policy("permit");
  fs::rename(manager::kLogin, "other");
  checkSession("permit", false, false, "");
  policy("permit");
  TEST_CHECK(::chmod(manager::kLogin, 0666) == 0);
  checkSession("permit", false, false, "");
  TEST_CHECK(::chmod(manager::kLogin, 0600) == 0);
  PamSession unavailable(Method::Interactive, -1);
  TEST_CHECK(!unavailable.authorize(user, "tty1", "."));
  for (const auto* mode : {"deny", "account-deny", "expired", "change", "identity", "invalid-conversation"}) {
    policy(mode);
    checkSession(mode, false, false, "");
  }
  scanPolicy(Method::Fingerprint, pam::kLoginFingerprint);
  scanPolicy(Method::Face, pam::kLoginFace);
  competingResults();
  failedScans();
  passwordDuringScan();
  policy("permit", "fail");
  checkSession("permit", true, false, "+O-");
  policy("permit");
  checkSession("permit", true, true, "+OC-");

  policy("permit", "alternate");
  checkSession("permit", true, true, "+OC-", {.vt = 7});

  // A cancelled channel cannot authorize a session even when the PAM stack otherwise permits it.
  int sockets[2];
  TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
  ::close(sockets[1]);
  {
    PamSession cancelled(Method::Interactive, sockets[0]);
    TEST_CHECK(!cancelled.authorize(user, "tty1", "."));
    TEST_CHECK(!cancelled.open(session, 1));
  }
  ::close(sockets[0]);
  keyrings(selector, policyFile);
  fs::current_path("/tmp");
  fs::remove_all(directory);
}
