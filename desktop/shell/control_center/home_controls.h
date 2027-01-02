#pragma once

#include "shell/control_center/control_registry.h"

#include <array>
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
class ScrollView;
struct wl_output;
struct ControlCenterConfig;
struct ControlCenterServices;

namespace control_center {
  // An empty title means the view's service is unavailable.
  using TabTitle = std::function<std::string_view(std::string_view)>;

  struct HomePreview {
    struct Item {
      Node* control;
      Node* placeholder;
      Node* visible() const;
    };
    struct Column {
      ScrollView* scroll = nullptr;
      std::vector<Item> items;
    };
    ControlCenterConfig& draft;
    wl_output* output;
    std::vector<ControlRegistry::CatalogEntry> catalog;
    std::array<Column, 2> columns;
  };

  class HomeControls {
  public:
    HomeControls();
    ~HomeControls();
    std::unique_ptr<Flex> build(
        const ControlCenterServices& services, const TabTitle& title, float scale,
        const std::function<std::unique_ptr<Node>(HomeCard)>& makeCard, HomePreview* preview
    );
    void sync(float opacity);
    void layout(Renderer& renderer, float scale, float width, float height);
    bool mounted() const { return m_root != nullptr; }
    bool compact() const { return !m_columns[0] || !m_columns[1]; }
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

    Flex* m_root = nullptr;
    std::array<ScrollView*, 2> m_columns{};
    Node* m_divider = nullptr;
    Flex* m_empty = nullptr;
    HomePreview* m_preview = nullptr;
    std::vector<Tile> m_tiles;
    std::vector<std::unique_ptr<ControlTile>> m_native;
    std::unordered_map<std::string, std::unique_ptr<PluginControl>> m_plugins;
  };
} // namespace control_center
