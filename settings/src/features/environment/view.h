#pragma once

#include "model/settings_state.h"

class Flex;

namespace pollen {
  class Dialogs;
}

namespace pollen::environment {
  using Save = std::function<void(VariableMap)>;
  void addControls(Flex& block, Dialogs& dialogs, const SettingsState::State& state, const Save& save);
} // namespace pollen::environment
