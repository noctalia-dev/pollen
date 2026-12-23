#pragma once

#include "catalog/catalog.h"

#include <functional>
#include <string>
#include <string_view>

namespace pollen {
  class Dialogs;

  struct ScratchpadPrompt {
    std::string message, confirm;
    StringList targets;
    std::function<void(std::string_view)> accept;
  };

  // Asks which scratchpad takes over the references to one that goes away.
  void openScratchpadPrompt(Dialogs& dialogs, ScratchpadPrompt request);
} // namespace pollen
