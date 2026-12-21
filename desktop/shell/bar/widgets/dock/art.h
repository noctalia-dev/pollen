#pragma once

#include "icons/icon_resolver.h"

#include <map>
#include <memory>
#include <string>
#include <tuple>

struct ColorSpec;
struct Config;
struct DockWidgetOptions;
class Node;
class Renderer;

namespace shell::dock {
  struct DockModel;
  struct Tile;

  class Art {
  public:
    void clear() { m_shadows.clear(); }
    void finishBinding() {
      std::erase_if(m_shadows, [](const auto& entry) { return !entry.second.used; });
      for (auto& entry : m_shadows) {
        entry.second.used = false;
      }
    }

    // edgeInset is the space between the resting icon and the screen-facing edge, or negative in compact mode.
    Node*
    add(Node& parent, Renderer& renderer, const Tile& tile, const DockModel& model, const DockWidgetOptions& options,
        const Config& config, float iconSize, bool shadow, ColorSpec tint, float edgeInset);

  private:
    using Pixels = std::shared_ptr<const ToplevelIconPixels>;
    struct Shadow {
      Pixels source;
      Pixels mask;
      bool used = false;
    };
    using Key = std::tuple<std::string, Pixels, bool, int, int>;

    IconResolver m_resolver;
    std::map<Key, Shadow> m_shadows;
  };
} // namespace shell::dock
