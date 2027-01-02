#include "auth/pam_protocol.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <security/pam_modules.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
  using namespace greeter::pam;

  int record(char event);

  constexpr std::string_view kProvider = "keyring-";

  int batch(const pam_conv& conversation) {
    const pam_message info{PAM_TEXT_INFO, "batch"};
    const pam_message password{PAM_PROMPT_ECHO_OFF, "Password"};
    const pam_message error{PAM_ERROR_MSG, "Use a new code"};
    const pam_message device{PAM_PROMPT_ECHO_ON, "Device"};
    const pam_message code{PAM_PROMPT_ECHO_OFF, "Code"};
    const pam_message* messages[]{&info, &password, &error, &device, &code};
    pam_response* replies = nullptr;
    const int rc = conversation.conv(5, messages, &replies, conversation.appdata_ptr);
    if (rc != PAM_SUCCESS || !replies) {
      return PAM_CONV_ERR;
    }
    const bool accepted = !replies[0].resp
        && replies[1].resp
        && std::string_view(replies[1].resp) == "first"
        && !replies[2].resp
        && replies[3].resp
        && std::string_view(replies[3].resp) == "key"
        && replies[4].resp
        && std::string_view(replies[4].resp) == "second";
    for (int i = 0; i < 5; ++i) {
      if (char* value = replies[i].resp) {
        ::explicit_bzero(value, std::strlen(value));
        std::free(value);
      }
    }
    std::free(replies);
    return accepted ? PAM_SUCCESS : PAM_AUTH_ERR;
  }

  // Bypass PAM's normal return path to exercise the client's terminal packet and child status checks.
  [[noreturn]] void invalidHelper(std::string_view mode) {
    if (mode == "eof") {
      ::_exit(EXIT_SUCCESS);
    }
    if (mode == "crash") {
      ::raise(SIGKILL);
    }
    if (mode == "forged") {
      const pid_t other = ::fork();
      if (other == 0) {
        ::_exit(sendFrame(kSocket, Kind::Result, kSuccess) ? EXIT_SUCCESS : EXIT_FAILURE);
      }
      int status;
      ::_exit(
          other > 0 && ::waitpid(other, &status, 0) == other && WIFEXITED(status) ? WEXITSTATUS(status) : EXIT_FAILURE
      );
    }
    if (mode == "bad-length" || mode == "bad-version") {
      Header header{kVersion, Kind::Result, static_cast<std::uint32_t>(kSuccess.size())};
      if (mode == "bad-length") {
        ++header.length;
      } else {
        ++header.version;
      }
      iovec parts[]{{&header, sizeof(header)}, {const_cast<char*>(kSuccess.data()), kSuccess.size()}};
      msghdr packet{.msg_iov = parts, .msg_iovlen = 2};
      ::_exit(::sendmsg(kSocket, &packet, MSG_NOSIGNAL) > 0 ? EXIT_SUCCESS : EXIT_FAILURE);
    }
    if (mode == "without-answer") {
      sendFrame(kSocket, Kind::Secret, "Question");
    }
    if (mode == "duplicate") {
      sendFrame(kSocket, Kind::Result, kSuccess);
    }
    sendFrame(kSocket, Kind::Result, mode == "bad-status" ? "ok!" : kSuccess);
    if (mode == "success-crash") {
      ::raise(SIGKILL);
    }
    ::_exit(mode == "success-failure" ? EXIT_FAILURE : EXIT_SUCCESS);
  }
} // namespace

extern "C" int pam_sm_authenticate(pam_handle_t* pamh, int flags, int argc, const char** argv) {
  if (argc >= 1 && std::string_view(argv[0]).starts_with(kProvider)) {
    return record(argv[0][kProvider.size()]);
  }
  const void* item = nullptr;
  if (argc != 1
      || !(static_cast<unsigned>(flags) & PAM_DISALLOW_NULL_AUTHTOK)
      || ::pam_get_item(pamh, PAM_CONV, &item) != PAM_SUCCESS
      || !item) {
    return PAM_SYSTEM_ERR;
  }
  const auto& conversation = *static_cast<const pam_conv*>(item);
  const std::string_view mode(argv[0]);
  if (mode == "batch") {
    return batch(conversation);
  }
  if (mode == "delayed") {
    const pam_message info{PAM_TEXT_INFO, "delayed"};
    const pam_message password{PAM_PROMPT_ECHO_OFF, "Password"};
    const pam_message* messages[]{&info, &password};
    pam_response* replies = nullptr;
    if (conversation.conv(2, messages, &replies, conversation.appdata_ptr) != PAM_SUCCESS || !replies) {
      return PAM_CONV_ERR;
    }
    std::free(replies[1].resp);
    std::free(replies);
    ::pam_fail_delay(pamh, 1'000'000);
    return PAM_AUTH_ERR;
  }
  if (mode == "status") {
    const pam_message info{PAM_TEXT_INFO, "status"};
    const pam_message password{PAM_PROMPT_ECHO_OFF, "Password"};
    const pam_message working{PAM_TEXT_INFO, "Working"};
    const pam_message still{PAM_ERROR_MSG, "Still working"};
    const pam_message* messages[]{&info, &password, &working, &still};
    pam_response* replies = nullptr;
    if (conversation.conv(4, messages, &replies, conversation.appdata_ptr) != PAM_SUCCESS || !replies) {
      return PAM_CONV_ERR;
    }
    std::free(replies[1].resp);
    std::free(replies);
    const unsigned left = ::alarm(0);
    ::alarm(left);
    return left > 0 ? PAM_SUCCESS : PAM_AUTH_ERR;
  }
  const pam_message info{PAM_TEXT_INFO, argv[0]};
  const pam_message* message = &info;
  pam_response* reply = nullptr;
  if (conversation.conv(1, &message, &reply, conversation.appdata_ptr) != PAM_SUCCESS) {
    return PAM_CONV_ERR;
  }
  std::free(reply);
  if (mode == "scanning") {
    // Let another method finish or cancel while this reader is busy.
    ::pause();
    return PAM_AUTH_ERR;
  }
  if (mode == "deny") {
    return PAM_AUTH_ERR;
  }
  if (mode == "invalid-conversation") {
    const pam_message unsupported{PAM_BINARY_PROMPT, "Not text"};
    message = &unsupported;
    conversation.conv(1, &message, &reply, conversation.appdata_ptr);
    return PAM_SUCCESS;
  }
  if (mode == "permit" || mode == "expired" || mode == "change" || mode == "account-deny" || mode == "identity") {
    return PAM_SUCCESS;
  }
  invalidHelper(mode);
}

extern "C" int pam_sm_acct_mgmt(pam_handle_t* pamh, int, int argc, const char** argv) {
  if (argc != 1) {
    return PAM_SERVICE_ERR;
  }
  const std::string_view mode(argv[0]);
  if (mode == "identity") {
    return ::pam_set_item(pamh, PAM_USER, ::getuid() == 0 ? "nobody" : "root");
  }
  if (mode == "expired") {
    return PAM_ACCT_EXPIRED;
  }
  if (mode == "change") {
    return PAM_NEW_AUTHTOK_REQD;
  }
  return mode == "account-deny" ? PAM_PERM_DENIED : PAM_SUCCESS;
}

namespace {
  int record(char event) {
    auto* out = std::fopen("events", "a");
    if (!out) {
      return PAM_SYSTEM_ERR;
    }
    const int written = std::fputc(event, out);
    return std::fclose(out) == 0 && written == event ? PAM_SUCCESS : PAM_SYSTEM_ERR;
  }
} // namespace

extern "C" int pam_sm_setcred(pam_handle_t*, int flags, int, const char**) {
  if (flags == PAM_ESTABLISH_CRED) {
    return record('+');
  }
  if (flags == PAM_DELETE_CRED) {
    return record('-');
  }
  return PAM_CRED_ERR;
}

extern "C" int pam_sm_open_session(pam_handle_t* pamh, int, int argc, const char** argv) {
  if (argc >= 1 && std::string_view(argv[0]).starts_with(kProvider)) {
    return record(argv[0][kProvider.size()]);
  }
  const bool alternate = argc == 1 && std::string_view(argv[0]) == "alternate";
  const void* tty = nullptr;
  if (argc != 1
      || ::pam_get_item(pamh, PAM_TTY, &tty) != PAM_SUCCESS
      || !tty
      || std::string_view(static_cast<const char*>(tty)) != (alternate ? "tty7" : "tty1")
      || !::pam_getenv(pamh, "XDG_VTNR")
      || std::string_view(::pam_getenv(pamh, "XDG_VTNR")) != (alternate ? "7" : "1")
      || record('O') != PAM_SUCCESS) {
    return PAM_SYSTEM_ERR;
  }
  return alternate || std::string_view(argv[0]) == "allow" ? PAM_SUCCESS : PAM_SESSION_ERR;
}

extern "C" int pam_sm_close_session(pam_handle_t*, int, int, const char**) { return record('C'); }
