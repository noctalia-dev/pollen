#pragma once

#include <chrono>
#include <functional>
#include <gpg-error.h>
#include <string>
#include <string_view>

namespace pollen::pinentry {
  struct Request {
    std::string title;
    std::string description;
    std::string error;
    std::string prompt;
    std::string confirm;
    std::string cancel;
    std::chrono::seconds timeout{60};
  };

  // The view borrows the password field's buffer for the duration of the reply only.
  using Reply = std::function<gpg_error_t(std::string_view)>;
  gpg_error_t ask(const Request& request, const Reply& reply);
} // namespace pollen::pinentry
