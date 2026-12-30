#pragma once

#include <format>
#include <string>
#include <string_view>
#include <sys/types.h>

namespace pollen::desktop::recovery {
  // Both ends know the start time and PID, even if Desktop fails before opening its log.
  inline std::string logRun(std::string_view start, pid_t pid) {
    if (start.empty() || start.size() > 19 || start.find_first_not_of("0123456789") != std::string_view::npos) {
      return {};
    }
    return std::format("{}-{}", start, pid);
  }

  void recordFailure(std::string_view start, pid_t pid, int status, int failures);
} // namespace pollen::desktop::recovery
