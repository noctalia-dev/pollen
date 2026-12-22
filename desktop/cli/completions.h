#pragma once

#include "cli/schema.h"

#include <span>
#include <string_view>

namespace pollen::desktop::cli {

  // The last word is the partial at the cursor. Exit 2 delegates paths to the shell, 3 command names.
  using PluginCompleter = void (*)(Completion, std::string_view);
  int completeWords(const Command& root, std::span<char* const> args, PluginCompleter completePlugins = nullptr);

} // namespace pollen::desktop::cli
