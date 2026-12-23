#pragma once

#include "scripting/runtime/script_event.h"
#include "scripting/script_runtime_types.h"

#include <functional>
#include <string_view>
#include <vector>

class ClipboardService;

namespace scripting {

  class ScriptApiContext;

  // Applies what a finished call asked of the shell. Main thread only. Watches and one-shot results report back
  // through `sink`. `togglePanel` replaces the shell's own panel toggle when set.
  void applySideEffects(
      const std::vector<ScriptSideEffect>& effects, ScriptApiContext& api, ClipboardService* clipboard,
      const std::function<void(std::string_view)>& togglePanel, const ScriptEventSink& sink
  );

} // namespace scripting
