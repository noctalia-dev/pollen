#pragma once

#include "features/apps/startup.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>

namespace pollen {
  class Dialogs;

  namespace apps {
    void openTypePicker(Dialogs& dialogs, std::function<void(const std::string& type)> choose);
  }

  namespace startup {
    // `choose` receives the command that launches the chosen application.
    void openAppPicker(
        Dialogs& dialogs, const StringList& exclude,
        std::function<std::unique_ptr<Node>(const apps::Application&, float size)> icon,
        std::function<void(Command)> choose
    );
    void openCommandEditor(Dialogs& dialogs, Command command, std::function<void(Command)> save);
  } // namespace startup
} // namespace pollen
