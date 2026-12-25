#pragma once

#include <string>

class DesktopWidgetsEditor;
struct DesktopWidgetState;
class Flex;

namespace desktop_widgets {

  Flex& addHeading(Flex& content, std::string title);
  Flex& addCard(Flex& content);
  bool addSettingControls(Flex& content, const DesktopWidgetState& state, DesktopWidgetsEditor& editor, bool compact);

} // namespace desktop_widgets
