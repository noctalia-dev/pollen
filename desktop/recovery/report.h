#pragma once

#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace pollen::desktop::recovery {
  // Both ends know the start time and PID, even if Desktop fails before opening its log.
  inline std::string logRun(std::string_view start, pid_t pid) {
    if (start.empty() || start.size() > 19 || start.find_first_not_of("0123456789") != std::string_view::npos) {
      return {};
    }
    return std::format("{}-{}", start, pid);
  }

  void recordFailure(std::string_view start, pid_t pid, int status, int failures);

  struct Reports {
    std::vector<std::string> newestFirst;
    bool incomplete = false;
  };

  Reports readReports();
  std::filesystem::path saveReport(const std::filesystem::path& directory, std::string_view text);
} // namespace pollen::desktop::recovery
