#pragma once

#include <chrono>
#include <expected>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  std::string socketPath();

  using Reply = std::expected<nlohmann::json, std::string>;
  using Deadline = std::chrono::steady_clock::time_point;

  Reply configDump(std::string_view socket, Deadline deadline);
  Reply configOverrides(
      std::string_view socket, const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll, Deadline deadline
  );
  Reply configReload(std::string_view socket, Deadline deadline);
  Reply palettes(std::string_view socket, Deadline deadline);
  Reply templates(std::string_view socket, Deadline deadline);
  Reply themePalette(std::string_view socket, Deadline deadline);
  Reply command(
      std::string_view socket, std::string_view name, std::span<const std::string_view> args, std::string_view cwd,
      Deadline deadline
  );
} // namespace pollen::desktop::ipc
