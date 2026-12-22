#pragma once

#include <chrono>
#include <expected>
#include <string>
#include <string_view>

namespace pollen::ipc {
  bool sameUser(int fd);

  // Send one newline-terminated frame and return the reply without its newline.
  std::expected<std::string, std::string> exchange(
      std::string_view peer, std::string_view path, std::string_view request,
      std::chrono::steady_clock::time_point deadline, bool requireSameUser = false
  );
} // namespace pollen::ipc
