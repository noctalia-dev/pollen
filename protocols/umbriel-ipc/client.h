#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::umbriel::ipc {
  std::string socketPath();
  // Opens a nonblocking stream for persistent IPC. Caller owns the fd; -1 on failure.
  [[nodiscard]] int connectSocket();

  using Reply = std::expected<nlohmann::json, std::string>;
  using Deadline = std::chrono::steady_clock::time_point;

  Reply action(std::string_view socket, nlohmann::json fields, Deadline deadline);
  enum class LockState { Unlocked, Pending, Locked };
  enum class HintOwner { None, Umbriel, Desktop };
  struct LockSnapshot {
    std::uint64_t id;
    LockState state;
    HintOwner logind;
  };
  using LockReply = std::expected<LockSnapshot, std::string>;
  LockReply parseLockSnapshot(const nlohmann::json& data);
  LockReply lock(std::string_view socket, Deadline deadline);
  Reply xwaylandSettings(std::string_view socket, std::string_view font, std::string_view iconTheme, Deadline deadline);
  Reply activateWorkspace(std::string_view socket, std::string_view id, std::string_view output, Deadline deadline);
  Reply windows(std::string_view socket, Deadline deadline);
  Reply layers(std::string_view socket, Deadline deadline);
  Reply outputs(std::string_view socket, Deadline deadline);
  Reply color(std::string_view socket, Deadline deadline);
  Reply tearing(std::string_view socket, Deadline deadline);
  // Every action Umbriel can run: name, arguments, summary and group.
  Reply actions(std::string_view socket, Deadline deadline);
  Reply globalShortcuts(std::string_view socket, Deadline deadline);
  Reply editGlobalShortcuts(std::string_view socket, const std::vector<std::string>& args, Deadline deadline);

  // An absent config section is a successful query with a null value.
  Reply configGet(std::string_view socket, std::string_view key, Deadline deadline);
  Reply configDump(std::string_view socket, Deadline deadline);
  // Every config key: path, type, limits, accepted values and built-in default.
  Reply configSchema(std::string_view socket, Deadline deadline);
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
