#pragma once

#include "cli/schema.h"

#include <string>
#include <string_view>

namespace pollen::desktop::cli {

  std::string renderHelp(const Command& command, std::string_view path);
  std::string renderArgsSpec(const Command& command);

} // namespace pollen::desktop::cli
