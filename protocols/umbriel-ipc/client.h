#pragma once

#include <chrono>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace pollen::umbriel::ipc {
  std::string socketPath();

  // An absent config section is a successful query with a null value.
  std::expected<nlohmann::json, std::string>
  configGet(std::string_view socket, std::string_view key, std::chrono::steady_clock::time_point deadline);
} // namespace pollen::umbriel::ipc
