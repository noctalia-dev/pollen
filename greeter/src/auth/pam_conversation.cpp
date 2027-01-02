#include "auth/pam_conversation.h"

#include "auth/pam_protocol.h"

#include <cstdlib>
#include <unistd.h>
#include <utility>

namespace greeter::pam {
  int SessionConversation::exchange(const pam_message& message, pam_response& reply) {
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
    if (fd < 0) {
      return kind == Kind::Info || kind == Kind::Error ? PAM_SUCCESS : PAM_CONV_ERR;
    }
    if (method != Method::Interactive) {
      // Only the foreground conversation may consume answers, even for a misconfigured scan service.
      if (kind != Kind::Info && kind != Kind::Error) {
        return PAM_CONV_ERR;
      }
      const auto status = method == Method::Face ? (kind == Kind::Info ? Kind::FaceInfo : Kind::FaceError)
                                                 : (kind == Kind::Info ? Kind::ScanInfo : Kind::ScanError);
      return sendFrame(fd, status, message.msg ? message.msg : "") ? PAM_SUCCESS : PAM_CONV_ERR;
    }
    // The limit pauses only while the user is asked for input. Status messages do not.
    if (verifyLimit && (kind == Kind::Secret || kind == Kind::Visible)) {
      ::alarm(0);
    }
    if (!awaitingPeer(fd) || !sendFrame(fd, kind, message.msg ? message.msg : "")) {
      return PAM_CONV_ERR;
    }
    if (kind == Kind::Info || kind == Kind::Error) {
      return PAM_SUCCESS;
    }
    Frame answer;
    if (answer.receive(fd) != Read::Packet) {
      return PAM_CONV_ERR;
    }
    // The interactive worker is the only reader until a scan wins. A wake request
    // must leave the current password question outstanding (greeter-manager).
    if (answer.kind() == Kind::StartFace && answer.text().empty() && requestFace) {
      auto request = std::exchange(requestFace, {});
      if (!request() || answer.receive(fd) != Read::Packet) {
        return PAM_CONV_ERR;
      }
    }
    if (answer.kind() != Kind::Answer) {
      return PAM_CONV_ERR;
    }
    if (verifyLimit) {
      ::alarm(verifyLimit);
    }
    reply.resp = ::strndup(answer.text().data(), answer.text().size());
    return reply.resp ? PAM_SUCCESS : PAM_BUF_ERR;
  }

  int SessionConversation::converse(int count, const pam_message** messages, pam_response** responses, void* data) {
    // A module can ignore PAM_CONV_ERR. Never let a broken conversation turn into a successful result.
    auto& channel = *static_cast<SessionConversation*>(data);
    auto& failed = channel.failed;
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
      const int rc = messages[i] ? channel.exchange(*messages[i], replies[i]) : PAM_CONV_ERR;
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

} // namespace greeter::pam
