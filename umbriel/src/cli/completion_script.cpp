#include "cli/complete.h"
#include "umbriel_completion_scripts.h"

#include <utility>

namespace umbriel {

  std::string completionScript(CompletionShell shell) {
    switch (shell) {
    case CompletionShell::Bash:
      return shell_completion::kBash;
    case CompletionShell::Zsh:
      return shell_completion::kZsh;
    case CompletionShell::Fish:
      return shell_completion::kFish;
    }
    std::unreachable();
  }

} // namespace umbriel
