#pragma once

#include "features/notifications/rules.h"
#include "model/settings_state.h"

class Flex;

namespace pollen {
  class Dialogs;
}

namespace pollen::notifications {
  using Save = std::function<void(Filters)>;
  std::string appLabel(const std::string& match);
  void addControls(Flex& block, Dialogs& dialogs, const SettingsState::State& state, const Save& save);
  void openEditor(
      Dialogs& dialogs, const std::shared_ptr<const Filters>& filters, std::size_t index, const Save& save,
      std::optional<int> inheritedDuration = {}
  );
} // namespace pollen::notifications
