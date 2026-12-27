#pragma once

#include "manager/session.h"

#include <csignal>

namespace greeter::manager {
  inline constexpr int kVT = POLLEN_LOGIN_VT;
  inline volatile sig_atomic_t stopping = 0;
  enum class Control : char { Authorized, Launch };
  bool activeVT();
  bool runGreeter(int control, const Identity& user, const std::string& path);
  bool runLogin(int control, uid_t greeter, int client);
} // namespace greeter::manager
