#pragma once

#include "cli/schema.h"

#include <array>

namespace pollen::desktop::cli {
  inline constexpr std::array kValidatePositionals{
      Positional{
          "file",
          "Check only this file, without loading includes or overrides",
          {},
          false,
          false,
          false,
          Completion::Path
      },
  };
  inline constexpr std::array kConfigCommands{
      Command{
          "validate",
          "Check the desktop configuration",
          "Without a file, check all configuration layers including saved Settings changes.",
          {},
          {},
          kValidatePositionals,
          {}
      },
      Command{
          "export",
          "Print the effective desktop configuration as TOML",
          "Resolve defaults, configuration files and saved Settings changes from disk. Check for private values before "
          "sharing.",
          "pollen-desktop config export > ~/pollen-effective.toml",
          {},
          {},
          {}
      },
  };
  inline constexpr std::array kDesktopCommands{
      Command{"config", "Check or export desktop settings offline", {}, {}, {}, {}, kConfigCommands},
  };
  inline constexpr Flag kVersionFlag{"--version", "-v", {}, "Show the desktop version", {}};
  inline constexpr Flag kUpperVersionFlag{{}, "-V", {}, "Show the desktop version", {}};
  inline constexpr std::array kDesktopFlags{kVersionFlag, kUpperVersionFlag};
  inline constexpr Command kDesktopCmd{"pollen-desktop",
                                       "Start the Pollen desktop",
                                       "Run without arguments to start the desktop.",
                                       {},
                                       kDesktopFlags,
                                       {},
                                       kDesktopCommands};
  static_assert(validateCommand(kDesktopCmd));
} // namespace pollen::desktop::cli
