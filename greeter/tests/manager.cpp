#include "auth/pam_protocol.h"
#include "manager/session.h"
#include "test_check.h"

#include <filesystem>
#include <fstream>
#include <sys/stat.h>

namespace {
  using namespace greeter;
  using manager::PamSession;
  namespace fs = std::filesystem;
  const manager::Identity user{.name = "test-account", .uid = 1000, .gid = 1000};
  const Session session{.env = {"XDG_SESSION_TYPE=wayland"}};

  void policy(const char* mode, const char* setup = "allow") {
    std::ofstream("pollen-login")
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

  void checkSession(const char* mode, bool accepted, bool opened, std::string_view expected, int vt = 1) {
    std::ofstream("events").close();
    int sockets[2];
    TEST_CHECK(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
    {
      PamSession login(PamSession::Role::User, sockets[0]);
      TEST_CHECK(login.authorize(user, "tty" + std::to_string(vt), ".") == accepted);
      TEST_CHECK(login.open(session, vt) == opened);
      TEST_CHECK(!login.open(session, vt));
      if (accepted) {
        pam::Frame info;
        TEST_CHECK(info.receive(sockets[1]) == pam::Read::Packet);
        TEST_CHECK(info.kind() == pam::Kind::Info && info.text() == mode);
      }
    }
    ::close(sockets[0]);
    ::close(sockets[1]);
    std::string events;
    std::ifstream("events") >> events;
    TEST_CHECK(events == expected);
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

  // Even a permissive fallback must not authorize a missing or writable login policy.
  policy("permit");
  fs::rename("pollen-login", "other");
  checkSession("permit", false, false, "");
  policy("permit");
  TEST_CHECK(::chmod("pollen-login", 0666) == 0);
  checkSession("permit", false, false, "");
  TEST_CHECK(::chmod("pollen-login", 0600) == 0);
  PamSession unavailable(PamSession::Role::User, -1);
  TEST_CHECK(!unavailable.authorize(user, "tty1", "."));
  for (const auto* mode : {"deny", "account-deny", "expired", "change", "identity", "invalid-conversation"}) {
    policy(mode);
    checkSession(mode, false, false, "");
  }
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
