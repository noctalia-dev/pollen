#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace terminal_launch {

  // An empty ID leaves the choice to the system.
  std::string preferred();
  [[nodiscard]] std::expected<void, std::string> setPreferred(std::string_view id);

  struct Options {
    std::vector<std::string> terminalCandidates;
    bool useSystemTerminalDiscovery = true;
  };

  std::optional<std::vector<std::string>> prepareCommand(std::string_view command, const Options& options = {});

  [[nodiscard]] bool launch(std::string_view command, const Options& options = {});

} // namespace terminal_launch
