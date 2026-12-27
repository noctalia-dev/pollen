#pragma once

#include "login/sessions.h"

#include <cstdio>
#include <filesystem>
#include <optional>
#include <span>
#include <sys/types.h>

namespace greeter::discovery {
  std::optional<std::filesystem::path> executable(const std::filesystem::path& program);
  std::vector<Session> scan(std::span<const std::filesystem::path> directories, uid_t owner);
  std::vector<Account> accounts(std::FILE* passwd, uid_t greeter);
} // namespace greeter::discovery
