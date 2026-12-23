#pragma once

#include <span>

namespace pollen::desktop::cli {
  int runDesktopCommand(std::span<char* const> args);
}
