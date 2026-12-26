#include "auth/pam_protocol.h"
#include "auth/session_user.h"

#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <security/pam_appl.h>
#include <sys/prctl.h>

namespace {
  using namespace greeter::pam;

  int exchange(const pam_message& message, pam_response& reply) {
    Kind kind;
    switch (message.msg_style) {
    case PAM_PROMPT_ECHO_OFF:
      kind = Kind::Secret;
      break;
    case PAM_PROMPT_ECHO_ON:
      kind = Kind::Visible;
      break;
    case PAM_TEXT_INFO:
      kind = Kind::Info;
      break;
    case PAM_ERROR_MSG:
      kind = Kind::Error;
      break;
    default:
      return PAM_CONV_ERR;
    }
    if (!awaitingPeer(kSocket) || !sendFrame(kSocket, kind, message.msg ? message.msg : "")) {
      return PAM_CONV_ERR;
    }
    if (kind == Kind::Info || kind == Kind::Error) {
      return PAM_SUCCESS;
    }
    Frame answer;
    if (answer.receive(kSocket) != Read::Packet || answer.kind() != Kind::Answer) {
      return PAM_CONV_ERR;
    }
    reply.resp = ::strndup(answer.text().data(), answer.text().size());
    return reply.resp ? PAM_SUCCESS : PAM_BUF_ERR;
  }

  int converse(int count, const pam_message** messages, pam_response** responses, void* data) {
    // A module can ignore PAM_CONV_ERR. Never let a broken conversation turn into a successful result.
    auto& failed = *static_cast<bool*>(data);
    if (failed) {
      return PAM_CONV_ERR;
    }
    failed = true;
    if (!messages || !responses || count <= 0 || count > PAM_MAX_NUM_MSG) {
      return PAM_CONV_ERR;
    }
    auto* replies = static_cast<pam_response*>(std::calloc(static_cast<std::size_t>(count), sizeof(pam_response)));
    if (!replies) {
      return PAM_BUF_ERR;
    }
    for (int i = 0; i < count; ++i) {
      const int rc = messages[i] ? exchange(*messages[i], replies[i]) : PAM_CONV_ERR;
      if (rc != PAM_SUCCESS) {
        for (int j = 0; j < i; ++j) {
          if (char* response = replies[j].resp) {
            ::explicit_bzero(response, std::strlen(response));
            std::free(response);
          }
        }
        std::free(replies);
        return rc;
      }
    }
    *responses = replies; // Ownership of the allocated responses passes to PAM.
    failed = false;
    return PAM_SUCCESS;
  }

  bool authenticate() {
    const uid_t uid = ::getuid();
    const std::string owner = greeter::sessionUser();
    if (owner.empty()) {
      return false;
    }
    bool failed = false;
    const pam_conv conversation{.conv = converse, .appdata_ptr = &failed};
    pam_handle_t* handle = nullptr;
    if (::pam_start(POLLEN_PAM_SERVICE, owner.c_str(), &conversation, &handle) != PAM_SUCCESS) {
      return false;
    }
    int rc = ::pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
    if (rc == PAM_SUCCESS && !failed) {
      rc = ::pam_acct_mgmt(handle, 0);
    }
    if (failed) {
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
    return ::pam_end(handle, rc) == PAM_SUCCESS && rc == PAM_SUCCESS && !failed;
  }
} // namespace

int main(int argc, char*[]) {
  using namespace greeter::pam;
  if (argc != 1
      || ::fcntl(kSocket, F_SETFD, FD_CLOEXEC) < 0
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
  const bool success = authenticate() && awaitingPeer(kSocket);
  return sendFrame(kSocket, Kind::Result, success ? kSuccess : kFailure) && success ? EXIT_SUCCESS : EXIT_FAILURE;
}
