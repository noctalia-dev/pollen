#pragma once

#include "auth/policy.h"

#include <functional>
#include <security/pam_appl.h>

namespace greeter::pam {
  struct SessionConversation {
    int fd;
    Method method = Method::Interactive;
    bool failed = false;
    // Seconds a verification may take after an answer before SIGALRM ends the
    // process. Zero sets no limit.
    unsigned verifyLimit = 0;
    std::function<bool()> requestFace;
    pam_conv callback() { return {.conv = converse, .appdata_ptr = this}; }

  private:
    int exchange(const pam_message& message, pam_response& reply);
    static int converse(int count, const pam_message** messages, pam_response** responses, void* data);
  };
} // namespace greeter::pam
