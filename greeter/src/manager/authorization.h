#pragma once

#include "auth/policy.h"

#include <functional>
#include <optional>

namespace greeter::manager {
  using pam::Method;
  enum class Control : char { StartFace, Authenticated, Select, Authorized, Prepare, Launch };

  // Only private worker sockets can report a completed PAM transaction.
  std::optional<Method> awaitAuthentication(
      int interactive, int fingerprint, int client, int watch, int screen, std::function<int()> startFace
  );
} // namespace greeter::manager
