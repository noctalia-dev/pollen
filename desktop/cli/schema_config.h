#pragma once

#include "cli/schema.h"

#include <array>
#include <string_view>

namespace pollen::desktop::cli {

  inline constexpr std::array kConfigValidatePositionals{
      Positional{"path", "Config file or directory; defaults to the active config", {}, false, false, false},
  };
  inline constexpr Command kConfigValidateCmd{
      "validate",
      "Check config validity",
      "With no path, validates the merged configuration the way the shell loads it:\n"
      "  - every *.toml in the active config dir, then\n"
      "  - the state-dir settings.toml overrides.\n\n"
      "With a directory path, validates only that directory's *.toml files.\n"
      "With a file path, validates only that file.\n\n"
      "Reports TOML syntax errors, unknown sections/settings, and bad values\n"
      "(wrong type, out-of-range, invalid enum/color). Exits 1 if any error is found.",
      {},
      {},
      kConfigValidatePositionals,
      {},
      false,
  };

  inline constexpr std::array kConfigSubcommands{
      kConfigValidateCmd,
  };
  inline constexpr Command kConfigCmd{
      "config", "Validate config", {}, {}, {}, {}, kConfigSubcommands, false,
  };

} // namespace pollen::desktop::cli
