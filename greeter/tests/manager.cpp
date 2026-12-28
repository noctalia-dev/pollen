#include "auth/pam_protocol.h"
#include "manager/authorization.h"
#include "manager/session.h"
#include "test_check.h"

#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

namespace {
  using namespace greeter;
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

  void checkSession(
      const char* mode, bool accepted, bool opened, std::string_view expected, int vt = 1,
      PamSession::Role role = PamSession::Role::User
  ) {
    std::ofstream("events").close();
    int sockets[2];
    TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
    {
      PamSession login(role, sockets[0]);
      TEST_CHECK(login.authorize(user, "tty" + std::to_string(vt), ".") == accepted);
      TEST_CHECK(login.open(session, vt) == opened);
      TEST_CHECK(!login.open(session, vt));
      if (accepted) {
        pam::Frame info;
        TEST_CHECK(info.receive(sockets[1]) == pam::Read::Packet);
        TEST_CHECK(
            info.kind() == (role == PamSession::Role::Fingerprint ? pam::Kind::ScanInfo : pam::Kind::Info)
            && info.text() == mode
        );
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

  void fingerprintPolicy() {
    constexpr auto role = PamSession::Role::Fingerprint;
    const auto* service = pam::kLoginFingerprint;
    // The existing "other" service in this fixture would allow a missing policy.
    checkSession("permit", false, false, "", 1, role);
    for (const auto* mode :
         {"batch", "deny", "account-deny", "change", "expired", "identity", "invalid-conversation"}) {
      policy(mode);
      fs::rename(manager::kLogin, service);
      checkSession(mode, false, false, "", 1, role);
    }
    policy("permit");
    fs::rename(manager::kLogin, service);
    TEST_CHECK(::chmod(service, 0666) == 0);
    checkSession("permit", false, false, "", 1, role);
    TEST_CHECK(::chmod(service, 0600) == 0);
    checkSession("permit", true, true, "+OC-", 1, role);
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
    using manager::Method;
    Pair primary, scan, client, screen;
    const auto select = [&] {
      return manager::awaitAuthentication(primary.fd[0], scan.fd[0], client.fd[0], -1, screen.fd[0]);
    };
    scan.complete();
    TEST_CHECK(select() == Method::Fingerprint);
    primary.complete();
    TEST_CHECK(select() == Method::Interactive);

    // Both results are queued before poll. Only the selected worker gets a grant.
    scan.complete();
    primary.complete();
    TEST_CHECK(select() == Method::Interactive);
    // A disconnected greeter also wins over a late success.
    TEST_CHECK(::shutdown(client.fd[1], SHUT_RDWR) == 0);
    TEST_CHECK(!select());

    Pair other;
    screen.complete();
    TEST_CHECK(!manager::awaitAuthentication(primary.fd[0], scan.fd[0], other.fd[0], -1, screen.fd[0]));

    Pair malformed;
    malformed.complete(manager::Control::Launch);
    TEST_CHECK(!manager::awaitAuthentication(malformed.fd[0], -1, other.fd[0], -1, -1));
  }
} // namespace

int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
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
  PamSession unavailable(PamSession::Role::User, -1);
  TEST_CHECK(!unavailable.authorize(user, "tty1", "."));
  for (const auto* mode : {"deny", "account-deny", "expired", "change", "identity", "invalid-conversation"}) {
    policy(mode);
    checkSession(mode, false, false, "");
  }
  fingerprintPolicy();
  competingResults();
  policy("permit", "fail");
  checkSession("permit", true, false, "+O-");
  policy("permit");
  checkSession("permit", true, true, "+OC-");

  policy("permit", "alternate");
  checkSession("permit", true, true, "+OC-", 7);

  // A cancelled channel cannot authorize a session even when the PAM stack otherwise permits it.
  int sockets[2];
  TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
  ::close(sockets[1]);
  {
    PamSession cancelled(PamSession::Role::User, sockets[0]);
    TEST_CHECK(!cancelled.authorize(user, "tty1", "."));
    TEST_CHECK(!cancelled.open(session, 1));
  }
  ::close(sockets[0]);
  fs::current_path("/tmp");
  fs::remove_all(directory);
}
