#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace pollen::umbriel::ipc {
  std::string socketPath();

  using Reply = std::expected<nlohmann::json, std::string>;
  using Deadline = std::chrono::steady_clock::time_point;

  // Sends one newline-terminated request frame and returns the raw reply line without the trailing newline.
  std::expected<std::string, std::string>
  exchange(std::string_view socket, std::string_view request, Deadline deadline);

  Reply windows(std::string_view socket, Deadline deadline);
  Reply layers(std::string_view socket, Deadline deadline);
  Reply outputs(std::string_view socket, Deadline deadline);

  // An absent config section is a successful query with a null value.
  Reply configGet(std::string_view socket, std::string_view key, Deadline deadline);
  Reply configDump(std::string_view socket, Deadline deadline);
  struct OutputPreview {
    std::uint64_t id;
    std::chrono::milliseconds timeout;
  };
  std::expected<OutputPreview, std::string>
  previewOutputs(std::string_view socket, const nlohmann::json& set, const nlohmann::json& unset, Deadline deadline);
  Reply confirmOutputs(std::string_view socket, std::uint64_t id, Deadline deadline);
  Reply revertOutputs(std::string_view socket, std::uint64_t id, Deadline deadline);
  Reply
  configOverrides(std::string_view socket, const nlohmann::json& set, const nlohmann::json& unset, Deadline deadline);
} // namespace pollen::umbriel::ipc
