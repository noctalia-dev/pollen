#pragma once

#include <chrono>
#include <gpg-error.h>
#include <optional>
#include <string>

namespace pollen::pinentry {
  class Agent;
  enum class Prompt { Passphrase, Confirmation, Message };

  struct Request {
    std::string title;
    std::string description;
    std::string error;
    std::string prompt;
    std::string confirm;
    std::string decline;
    std::string cancel;
    std::optional<std::string> repeat;
    std::string repeatError;
    std::string repeatOk;
    std::optional<std::string> quality;
    std::string qualityHint;
    std::chrono::seconds timeout{60};
  };

  gpg_error_t ask(const Request& request, Prompt prompt, Agent& agent);
} // namespace pollen::pinentry
