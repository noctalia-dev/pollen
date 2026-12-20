#pragma once

#include <string>

namespace pollen::desktop::launcher {

  struct DmenuSocketPathResult {
    std::string path;
    std::string error;
  };

  DmenuSocketPathResult resolveDmenuSocketPath();

} // namespace pollen::desktop::launcher
