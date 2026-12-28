#pragma once

#include <optional>

namespace greeter::manager {
  enum class Method { Interactive, Fingerprint };
  enum class Control : char { Authenticated, Select, Authorized, Prepare, Launch };

  // Only private worker sockets can report a completed PAM transaction.
  std::optional<Method> awaitAuthentication(int interactive, int fingerprint, int client, int watch, int screen);
} // namespace greeter::manager
