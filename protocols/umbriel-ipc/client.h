#pragma once

#include <chrono>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace pollen::umbriel::ipc {
  std::string socketPath();

  using Reply = std::expected<nlohmann::json, std::string>;
  using Deadline = std::chrono::steady_clock::time_point;

  Reply windows(std::string_view socket, Deadline deadline);
  Reply layers(std::string_view socket, Deadline deadline);
  Reply outputs(std::string_view socket, Deadline deadline);

  // An absent config section is a successful query with a null value.
  Reply configGet(std::string_view socket, std::string_view key, Deadline deadline);
  Reply configDump(std::string_view socket, Deadline deadline);
  Reply setRuntimeOutputs(std::string_view socket, const nlohmann::json& outputs, Deadline deadline);
  Reply unsetRuntimeOutputs(std::string_view socket, Deadline deadline);
  Reply
  configOverrides(std::string_view socket, const nlohmann::json& set, const nlohmann::json& unset, Deadline deadline);
} // namespace pollen::umbriel::ipc
