#include "auth/pam_conversation.h"
#include "auth/pam_protocol.h"
#include "auth/policy.h"
#include "auth/session_user.h"

#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <security/pam_appl.h>
#include <sys/prctl.h>

namespace {
  using namespace greeter::pam;

  bool authenticate(Method method) {
    const uid_t uid = ::getuid();
    const std::string owner = greeter::sessionUser();
    if (owner.empty()) {
      return false;
    }
    const auto* scanService = method == Method::Face ? kUnlockFace
        : method == Method::Fingerprint              ? kUnlockFingerprint
                                                     : nullptr;
    if (scanService
        && (!installed(scanService) || ::access((std::string(kPolicyDir) + "/" + scanService).c_str(), R_OK) != 0)) {
      return false;
    }
    SessionConversation channel{kSocket, method};
    if (!scanService) {
      // Wait for an abandoned helper to finish, including PAM's failure delay.
      // The kernel drops the lock when its owner exits.
      struct flock lock{};
      lock.l_type = F_WRLCK;
      lock.l_whence = SEEK_SET;
      if (::fcntl(kLock, F_SETLKW, &lock) != 0) {
        return false;
      }
      // An abandoned helper must not hold the lock forever.
      channel.verifyLimit = 60;
    }
    const auto conversation = channel.callback();
    pam_handle_t* handle = nullptr;
    if (::pam_start(scanService ? scanService : POLLEN_PAM_SERVICE, owner.c_str(), &conversation, &handle)
        != PAM_SUCCESS) {
      return false;
    }
    int rc = ::pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
    if (rc == PAM_SUCCESS && !channel.failed) {
      rc = ::pam_acct_mgmt(handle, 0);
    }
    ::alarm(0);
    if (channel.failed) {
      rc = PAM_CONV_ERR;
    }
    if (rc == PAM_SUCCESS) {
      const void* user = nullptr;
      if (::pam_get_item(handle, PAM_USER, &user) != PAM_SUCCESS
          || !user
          || ::getuid() != uid
          || greeter::sessionUser(static_cast<const char*>(user)).empty()) {
        rc = PAM_USER_UNKNOWN;
      }
    }
    return ::pam_end(handle, rc) == PAM_SUCCESS && rc == PAM_SUCCESS && !channel.failed;
  }
} // namespace

int main(int argc, char* argv[]) {
  using namespace greeter::pam;
  auto method = Method::Interactive;
  if (argc == 2 && std::string_view(argv[1]) == kFingerprintOption) {
    method = Method::Fingerprint;
  } else if (argc == 2 && std::string_view(argv[1]) == kFaceOption) {
    method = Method::Face;
  } else if (argc != 1) {
    return EXIT_FAILURE;
  }
  if (::fcntl(kSocket, F_SETFD, FD_CLOEXEC) < 0
      || ::fcntl(kLock, F_SETFD, FD_CLOEXEC) < 0
      || ::prctl(PR_SET_DUMPABLE, 0) != 0
      || ::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0) {
    return EXIT_FAILURE;
  }
  ucred peer{};
  socklen_t size = sizeof(peer);
  if (::getsockopt(kSocket, SOL_SOCKET, SO_PEERCRED, &peer, &size) < 0
      || peer.pid != ::getppid()
      || peer.uid != ::getuid()) {
    return EXIT_FAILURE;
  }
  const bool success = authenticate(method) && awaitingPeer(kSocket);
  return sendFrame(kSocket, Kind::Result, success ? kSuccess : kFailure) && success ? EXIT_SUCCESS : EXIT_FAILURE;
}
