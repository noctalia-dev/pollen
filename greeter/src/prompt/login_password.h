#pragma once

#include "auth/attempt.h"
#include "conversation.h"
#include "util/string_utils.h"

#include <string_view>

namespace greeter {
  // The masked input owns the only copy. Until PAM starts, the greeter must
  // expire it itself, including when a short suspend interrupts typing.
  class LoginPassword {
  public:
    void edited() {
      m_clock = {};
      const auto now = pam::bootMs();
      m_deadline = now < 0 ? 0 : now + pam::kTimeoutMs;
    }

    bool expired() const {
      const auto now = pam::bootMs();
      return now < 0 || now >= m_deadline || !m_clock.awake();
    }

    // Echo-off alone can also mean a PIN, one-time code or new password.
    // Compare the entire prompt before any truncation for display (loginPassword).
    static bool matches(Message kind, std::string_view text, std::string_view password) {
      text = StringUtils::trimView(text);
      if (text.ends_with(':')) {
        text.remove_suffix(1);
      }
      return kind == Message::Secret && !text.empty() && (text == "Password" || text == password);
    }

  private:
    pam::AttemptClock m_clock;
    std::int64_t m_deadline = 0;
  };
} // namespace greeter
