#pragma once

#include <span>

class Flex;

namespace pollen {
  struct PageHost;
  struct Setting;
  class SettingControls;

  void addDesktopShortcuts(
      Flex& content, const PageHost& page, SettingControls& controls, std::span<const Setting* const> fields
  );
} // namespace pollen
