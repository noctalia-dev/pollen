#pragma once

#include "ui/controls/virtual_grid_view.h"
#include "ui/palette.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;
class Renderer;
struct LauncherResult;

struct LauncherListStyle {
  float scale = 1.0F;
  bool showIcons = true;
  bool showAppOriginIndicator = true;
  bool compact = false;
  bool showPinMarker = true;
  bool wallpaper = false;
  std::optional<ColorSpec> appIconColorizeTint;
  std::optional<ColorSpec> listItemBackground;
};

LauncherListStyle launcherListStyleFrom(const ConfigService& config, float scale, float cardOpacity);

float launcherGridIconSize(const LauncherListStyle& style);
float launcherRowHeight(Renderer& renderer, const LauncherListStyle& style);
float launcherAppGridCellHeight(Renderer& renderer, const LauncherListStyle& style, float wrapWidth);
// For use before there is a renderer to measure text with.
float launcherRowHeightEstimate(const LauncherListStyle& style);
float launcherAppGridCellHeightEstimate(const LauncherListStyle& style);

// Folds line breaks and tabs into single spaces.
std::string launcherSingleLine(std::string_view text);

enum class LauncherResultLayout : std::uint8_t { List, Grid };

// Draws results as list rows or grid tiles and tracks the drag that reorders pinned ones.
class LauncherResultAdapter final : public VirtualGridAdapter {
public:
  struct Callbacks {
    std::function<void(std::size_t index)> activate;
    std::function<void(std::size_t index, float anchorX, float anchorY)> secondaryActivate;
    std::function<void(std::size_t source, std::size_t target)> reorder;
  };

  // `results` must outlive the adapter.
  LauncherResultAdapter(
      LauncherResultLayout layout, LauncherListStyle style, const std::vector<LauncherResult>& results,
      Callbacks callbacks
  );

  void setListStyle(LauncherListStyle style) { m_style = style; }
  void setRenderer(Renderer* renderer) { m_renderer = renderer; }
  // Returns true when the value changed.
  bool setReorderEnabled(bool enabled);

  std::size_t itemCount() const override { return m_results.size(); }
  [[nodiscard]] std::unique_ptr<Node> createTile() override;
  void bindTile(Node& tile, std::size_t index, ItemState state) override;
  std::string itemTooltip(std::size_t index) const override;
  std::optional<TooltipAnchorInsets>
  itemTooltipAnchorInsets(std::size_t index, float cellWidth, float cellHeight, bool overlayHovered) const override;
  bool overlayHitTest(
      std::size_t index, float cellLocalX, float cellLocalY, float cellWidth, float cellHeight
  ) const override;
  bool
  onPointerPress(std::size_t index, float cellLocalX, float cellLocalY, float cellWidth, float cellHeight) override;
  bool onPointerDrag(
      std::optional<std::size_t> index, float localX, float localY, float cellWidth, float cellHeight
  ) override;
  PointerReleaseResult onPointerRelease(std::optional<std::size_t> index) override;
  void onPointerCancel() override;
  void onActivate(std::size_t index) override;
  void onSecondaryActivate(std::size_t index, float anchorX, float anchorY) override;

private:
  bool isReorderable(std::size_t index) const;

  LauncherResultLayout m_layout;
  LauncherListStyle m_style;
  const std::vector<LauncherResult>& m_results;
  Callbacks m_callbacks;
  Renderer* m_renderer = nullptr;
  bool m_reorderEnabled = false;
  std::optional<std::size_t> m_dragSourceIndex;
  std::optional<std::size_t> m_dropIndex;
  bool m_dragging = false;
};
