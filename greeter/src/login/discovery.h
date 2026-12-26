#pragma once

#include "login/sessions.h"

#include <cstdio>
#include <filesystem>
#include <span>
#include <sys/types.h>

namespace greeter::discovery {
  std::vector<Session> scan(std::span<const std::filesystem::path> directories, uid_t owner);
  std::vector<std::string> accounts(std::FILE* passwd, uid_t greeter);
} // namespace greeter::discovery
