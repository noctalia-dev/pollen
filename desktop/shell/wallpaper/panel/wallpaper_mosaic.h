#pragma once

#include "render/animation/animation_manager.h"
#include "render/core/texture_handle.h"
#include "render/scene/custom_draw_node.h"
#include "shell/wallpaper/panel/wallpaper_mosaic_layout.h"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class Flex;
class Glyph;
class InputArea;
class Label;
class Renderer;
class ScrollView;
class ThumbnailService;
struct WallpaperEntry;

class WallpaperMosaic final : public CustomDrawNode {
public:
  WallpaperMosaic(
      ScrollView& scroll, ThumbnailService* thumbnails, const std::vector<WallpaperEntry>& entries, float scale,
      std::function<void()> changed, std::function<void(std::size_t)> activate
  );
  ~WallpaperMosaic() override;

  void reset(std::string_view current, bool filtering);
  bool move(int dx, int dy);
  std::size_t index() const noexcept { return m_index; }
  void resize(Renderer& renderer, float width, float height);
  void refreshTextures(std::string_view current);
  void draw(RenderBackend& backend, const CustomDrawContext& context) const override;

private:
  using Frame = wallpaper::mosaic::Frame;
  struct Previous {
    Frame frame;
    TextureHandle texture;
    int targetPx;
    float emphasis;
    bool matched = false;
  };
  struct Emphasis {
    float amount = 0;
    AnimationManager::Id spring = 0;
  };
  struct Tile {
    Flex* placeholder = nullptr;
    Glyph* icon = nullptr;
    Label* folderName = nullptr;
    bool current = false;
    std::string path;
    TextureHandle texture;
  };
  void bindVisible(std::size_t first, std::size_t end, int target);
  void saveFrames();
  void releaseFrames();
  void animateResults();
  Frame frame(std::size_t index) const;
  Frame glow() const;
  float emphasis(std::size_t index) const;
  void reveal();
  void positionTiles();
  std::optional<std::size_t> hit(float x, float y) const;
  void highlight(std::size_t index);
  void animateEmphasis(std::size_t index);

  ScrollView& m_scroll;
  float m_scale;
  ThumbnailService* m_thumbnails;
  const std::vector<WallpaperEntry>& m_entries;
  std::function<void()> m_changed;
  std::function<void(std::size_t)> m_activate;
  InputArea* m_input = nullptr;
  Flex* m_check = nullptr;
  std::vector<Tile> m_tiles;
  wallpaper::mosaic::Layout m_layout;
  std::size_t m_index = 0;
  std::size_t m_first = 0;
  std::size_t m_end = 0;
  std::unordered_map<std::string, Previous> m_previous;
  Frame m_previousGlow{};
  float m_resultsProgress = 1;
  float m_resultsOffset = 0;
  bool m_filtering = false;
  bool m_rebuild = true;
  bool m_keyboard = false;
  std::optional<std::size_t> m_pressed;
  // Key by entry so recycling a thumbnail during a scroll cannot transfer its zoom.
  std::unordered_map<std::size_t, Emphasis> m_emphasis;
  float m_pointerX = -1;
  float m_pointerY = -1;
  std::string m_current;
  int m_targetPx = 0;
  float m_viewport = 0;
  float m_checkSize = 0;
};
