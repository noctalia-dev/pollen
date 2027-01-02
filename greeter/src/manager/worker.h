#pragma once

#include "manager/authorization.h"
#include "manager/session.h"
#include "manager/terminal.h"

#include <csignal>

namespace greeter::manager {
  inline volatile sig_atomic_t stopping = 0;
  struct LoginPolicy {
    const Identity& greeter;
    const std::string& keyring;
  };
  struct Prepared {
    uid_t owner;
    bool requiresHandoff;
  };
  struct Target {
    int vt;
    const std::string& handoff;
    std::string tty() const { return "tty" + std::to_string(vt); }
  };
  bool runGreeter(int control, const Identity& user, const std::string& path, const Target& target);
  bool runLogin(
      int control, const LoginPolicy& policy, int client, std::string_view account, Method method, const Target& target
  );
} // namespace greeter::manager
