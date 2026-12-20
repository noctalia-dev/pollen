#pragma once

#include "config/config_types.h"
#include "shell/control_center/shortcut_registry.h"

#include <functional>
#include <optional>
#include <vector>

class Button;
class Flex;
class Label;
struct ControlCenterServices;

namespace control_center {

  // An empty title means the view is hidden or its service is unavailable.
  using VisibleTabTitle = std::function<std::string_view(std::string_view)>;

  class ShortcutGrid {
  public:
    std::unique_ptr<Flex> create(const ControlCenterServices& services, const VisibleTabTitle& tabTitle, float scale);
    void sync(float opacity);
    void setActive(bool active);
    void onClose();

  private:
    struct Tile {
      std::unique_ptr<Shortcut> shortcut;
      Flex* root = nullptr;
      Button* action = nullptr;
      Button* details = nullptr;
      Label* title = nullptr;
      Label* status = nullptr;
      std::optional<bool> active;

      std::unique_ptr<Flex> create(float scale, bool labels, bool compact, std::string_view titleKey);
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
