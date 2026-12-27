#pragma once

#include "manager/session.h"
#include "manager/terminal.h"

#include <csignal>

namespace greeter::manager {
  inline volatile sig_atomic_t stopping = 0;
  enum class Control : char { Authorized, Prepare, Launch };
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
  bool runLogin(int control, uid_t greeter, int client, const Target& target);
} // namespace greeter::manager
