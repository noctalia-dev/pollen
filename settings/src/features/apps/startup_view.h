#pragma once

#include "features/apps/startup.h"

#include <functional>
#include <memory>

class Flex;
class Node;

namespace pollen::startup {
  struct Actions {
    std::function<std::unique_ptr<Node>(const apps::Application&)> icon;
    std::function<void()> pick;
    std::function<void(Command)> edit;
    std::function<void(const StringList&)> change;
  };

  void addControls(Flex& block, const StringList& commands, const Actions& actions);
  void
  buildEditor(Flex& body, Flex& footer, Command& command, std::function<void()> submit, std::function<void()> cancel);
} // namespace pollen::startup
