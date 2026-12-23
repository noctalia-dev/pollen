#pragma once

#include "catalog/catalog.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace pollen {
  class Dialogs;
  class Model;

  // `optional` offers no scratchpad as the first choice.
  std::unique_ptr<Node> scratchpadSelect(
      const Model& model, std::string_view current, float width, bool optional,
      std::function<void(const std::string&)> onChange
  );

  struct ScratchpadPrompt {
    std::string message, confirm;
    StringList targets;
    std::function<void(std::string_view)> accept;
  };

  // Asks which scratchpad takes over the references to one that goes away.
  void openScratchpadPrompt(Dialogs& dialogs, ScratchpadPrompt request);
} // namespace pollen
