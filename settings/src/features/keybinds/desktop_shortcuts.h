#pragma once

class Flex;

namespace pollen {
  struct PageHost;
  class SettingControls;

  void addDesktopShortcuts(Flex& content, const PageHost& page, SettingControls& controls);
} // namespace pollen
