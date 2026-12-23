#pragma once

#include "shell/control_center/control_registry.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Flex;
class Node;
class PluginControl;
class Renderer;
class SplitButton;
struct ControlCenterConfig;
struct ControlCenterServices;

namespace control_center {
  // An empty title means the view's service is unavailable.
  using TabTitle = std::function<std::string_view(std::string_view)>;

  class HomeControls {
  public:
    HomeControls();
    ~HomeControls();
    void build(
        Flex* left, Flex* right, const ControlCenterConfig& config, const ControlCenterServices& services,
        const TabTitle& title, float scale, const std::function<std::unique_ptr<Node>(HomeCard)>& makeCard
    );
    void sync(float opacity);
    void reconcileCards(Renderer& renderer, float scale);
    void setActive(bool active);
    void onClose();

  private:
    struct Tile {
      ControlTile& control;
      SplitButton* button = nullptr;
      bool activeOnly = false;

      std::unique_ptr<Flex> create(float scale, bool labels, std::string_view titleKey);
      void sync(float opacity);
    };

    std::vector<Tile> m_tiles;
    std::vector<std::unique_ptr<ControlTile>> m_native;
    std::unordered_map<std::string, std::unique_ptr<PluginControl>> m_plugins;
  };
} // namespace control_center
