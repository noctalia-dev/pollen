#pragma once

class DesktopWidgetsEditor;
struct DesktopWidgetState;
class Flex;

namespace desktop_widgets {

  bool addSettingControls(Flex& content, const DesktopWidgetState& state, DesktopWidgetsEditor& editor, bool compact);

} // namespace desktop_widgets
