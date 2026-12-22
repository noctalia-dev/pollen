#pragma once

#include "config/config_types.h"
#include "shell/control_center/shortcut_registry.h"

#include <functional>
#include <vector>

class SplitButton;
class Flex;
class Label;
struct ControlCenterServices;

namespace control_center {

  // An empty title means the view's service is unavailable.
  using TabTitle = std::function<std::string_view(std::string_view)>;

  class ShortcutGrid {
  public:
    std::unique_ptr<Flex> create(const ControlCenterServices& services, const TabTitle& tabTitle, float scale);
    void sync(float opacity);
    void setActive(bool active);
    void onClose();

  private:
    struct Tile {
      std::unique_ptr<Shortcut> shortcut;
      SplitButton* button = nullptr;

      std::unique_ptr<Flex> create(float scale, bool labels, std::string_view titleKey);
      void sync(float opacity);
    };

    void loadShortcuts(const ControlCenterServices& services);
    std::unique_ptr<Flex> pager(float scale);
    std::vector<Tile> m_tiles;
    PluginsConfig m_plugins;
    Label* m_pageLabel = nullptr;
    std::size_t m_page = 0;
  };

} // namespace control_center
