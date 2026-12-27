#pragma once

#include <security/pam_appl.h>

namespace greeter::pam {
  struct SessionConversation {
    int fd;
    enum class Mode { Interactive, Fingerprint };
    Mode mode = Mode::Interactive;
    bool failed = false;
    pam_conv callback() { return {.conv = converse, .appdata_ptr = this}; }

  private:
    int exchange(const pam_message& message, pam_response& reply);
    static int converse(int count, const pam_message** messages, pam_response** responses, void* data);
  };
} // namespace greeter::pam
