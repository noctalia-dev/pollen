#pragma once

#include "cli/schema.h"

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pollen::desktop::cli {

  struct ParsedArgs {
    std::vector<std::pair<const Flag*, std::string_view>> flagValues;
    std::vector<std::string_view> positionals;
    std::string joinedRemaining;
    bool helpRequested = false;

    bool has(std::string_view canonicalName) const;
    std::string_view value(std::string_view canonicalName) const;
    std::string_view valueOr(std::string_view canonicalName, std::string_view defaultValue) const;
    std::vector<std::string_view> values(std::string_view canonicalName) const;
  };

  struct ArgScan {
    ParsedArgs parsed;
    const Command* command;
    std::size_t first = 0;
    bool options = true;
    const Flag* pending = nullptr;
  };

  std::expected<ArgScan, std::string> scanArgs(const Command& root, std::span<const std::string_view> args);

  // Reserve enough words for required arguments after an optional target.
  constexpr bool skipOptional(const Positional& positional, std::size_t remaining, std::size_t required) {
    return !positional.required && remaining <= required;
  }

  std::expected<ParsedArgs, std::string> parseArgs(const Command& command, std::span<const std::string_view> args);

  std::optional<ParsedArgs> parseOrReport(const Command& command, std::string_view path, std::span<char* const> args);

} // namespace pollen::desktop::cli
