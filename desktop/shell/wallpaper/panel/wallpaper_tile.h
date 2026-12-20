#pragma once

#include "render/scene/node.h"
#include "shell/wallpaper/panel/wallpaper_scanner.h"

#include <string>

class Box;
class Flex;
class Glyph;
class Image;
class Label;
class Renderer;
class ThumbnailService;

// VirtualGridView owns pointer input and reuses these cells as the gallery scrolls.
class WallpaperTile final : public Node {
public:
  WallpaperTile(float cellWidth, float cellHeight, float contentScale);
  ~WallpaperTile() override;

  // Update the tile's outer cell size and recompute internal frame sizes so
  // the thumbnail/glyph/label adapt to viewport-driven cell dimensions
  // (used by VirtualGridView, which resizes pool tiles on scroll/resize).
  void setCellSize(float cellWidth, float cellHeight);

  // Non-owning pointer to the shared async thumbnail service. If null, tiles
  // will leave their image blank.
  void setThumbnailService(ThumbnailService* service);

  // Bind the tile to an entry. For image entries, a thumbnail is requested
  // from the service; if the previous binding was also an image, its
  // thumbnail is released first so the service only holds textures for the
  // currently bound entries.
  void setEntry(const WallpaperEntry& entry, Renderer& renderer);

  void refreshThumbnail(Renderer& renderer);

  // Show or hide the filename caption. The grid shortens its cells by
  // captionHeight() while hidden, so the thumbnail keeps the same size.
  void setShowName(bool showName);

  void setSelected(bool selected);
  void setCurrent(bool current);
  void setHoveredVisual(bool hovered);
  // Space a filename caption reserves in a tile
  static float captionHeight(float contentScale) noexcept;

  const WallpaperEntry* entry() const noexcept { return m_hasEntry ? &m_entry : nullptr; }

private:
  void applyVisualState();
  void layoutThumbOverlays();
  void doLayout(Renderer& renderer) override;
  void releaseThumbnail();
  // Thumbnail long-edge in physical pixels for this tile's current display size.
  int thumbnailTargetPx(const Renderer& renderer) const;

  float m_cellWidth;
  float m_cellHeight;
  float m_contentScale;
  float m_thumbFrameWidth = 0.0F;
  float m_thumbFrameHeight = 0.0F;

  Flex* m_check = nullptr;
  Flex* m_layout = nullptr;
  Box* m_thumbHost = nullptr;
  Image* m_thumb = nullptr;
  Glyph* m_folderGlyph = nullptr;
  Glyph* m_loadingGlyph = nullptr;
  Label* m_label = nullptr;

  WallpaperEntry m_entry;
  bool m_hasEntry = false;
  bool m_selected = false;
  bool m_current = false;
  bool m_hoveredVisual = false;
  bool m_showName = true;
  std::string m_thumbPath;
  int m_thumbTargetPx = 0;
  ThumbnailService* m_thumbnails = nullptr;
};
