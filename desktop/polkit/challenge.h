#pragma once

#include <optional>
#include <string>
#include <utility>

namespace pollen::desktop::polkit {
  struct Challenge {
    struct Question {
      std::string text;
      bool echo;
    };

    std::string message;
    std::string account;
    std::string program;
    std::string icon;
    std::optional<Question> question;
    std::string notice;
    bool error = false;

    void ask(std::string text, bool echo) {
      // A new prompt supersedes device instructions. Keep a failure visible during a retry.
      if (!error) {
        notice.clear();
      }
      question = Question{std::move(text), echo};
    }

    void answered() {
      question.reset();
      notice.clear();
      error = false;
    }

    void showNotice(std::string text, bool isError) {
      if (text.empty()) {
        return;
      }
      notice = std::move(text);
      error = isError;
    }

    void reject(std::string fallback) {
      question.reset();
      if (!error) {
        showNotice(std::move(fallback), true);
      }
    }
  };
} // namespace pollen::desktop::polkit
