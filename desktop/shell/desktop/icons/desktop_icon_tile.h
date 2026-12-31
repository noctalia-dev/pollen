#pragma once

#include "config/types/desktop_icons.h"
#include "shell/desktop/icons/desktop_icon_layout.h"
#include "shell/desktop/icons/desktop_previews.h"
#include "ui/item_state.h"

class AnimationManager;
class IconResolver;
class Image;
struct LayoutRect;
class Node;
class Surface;
class Renderer;

namespace desktop_icon {
  struct Tile {
    DesktopIconCell cell;
    Box* box;
    Box* target;
    Glyph* glyph;
    Label* label;
    Node* artwork;
    Image* preview = nullptr;
    DesktopPreviews::Source source;
    bool panel = false;

    void updatePreview(Renderer& renderer) const;
    bool contains(float x, float y) const;
    void paint(ItemState state) const;
  };

  struct TileLayer {
    std::vector<Tile> tiles;
    std::optional<DesktopIconCell> selection;
    Box* fullName = nullptr;
    Label* compactName = nullptr;

    void showName(Node& scene, Renderer& renderer, std::optional<DesktopIconCell> cell, LayoutRect bounds);
    void updateInputRegion(Surface& surface) const;
    std::optional<DesktopIconCell> hit(float x, float y, const DesktopIconLayout::Selection* skip = nullptr) const;
  };

  // Consumed by the next grid layout, once the new grid cells are known.
  struct GroupMotion {
    std::filesystem::path cover;
    std::vector<std::filesystem::path> released;
    float x = 0;
    float y = 0;
    void play(AnimationManager& animations, const Tile& tile, const std::filesystem::path& path) const;
  };

  float iconSize(DesktopIconSize size);
  void animatePreview(AnimationManager& animations, const Tile& tile, std::size_t existing);
  std::string resolveIcon(IconResolver& resolver, const DesktopFile& file, int pixels);
  Tile fileTile(
      Node& parent, DesktopIconCell cell, const DesktopFile& file, const std::string& icon, float size, float width,
      float height, bool insertHint, Renderer& renderer, DesktopPreviews::Source source, bool panel = false
  );
  Tile groupTile(
      Node& parent, DesktopIconCell cell, const DesktopIconGroup& group, std::span<const DesktopFile> files,
      IconResolver& icons, float size, float width, float height, bool insertHint, Renderer& renderer
  );
} // namespace desktop_icon
