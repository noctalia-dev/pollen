#pragma once

#include "ui/controls/virtual_grid_view.h"
#include "ui/palette.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class ClipboardHistory;
class Renderer;

float clipboardListRowHeight(Renderer& renderer, float scale);

// Draws the filtered history entries as list rows.
class ClipboardListAdapter final : public VirtualGridAdapter {
public:
  // `filteredIndices` holds positions in `history`. Both must outlive the adapter.
  ClipboardListAdapter(
      float scale, ClipboardHistory& history, const std::vector<std::size_t>& filteredIndices,
      std::optional<ColorSpec> listItemBackground, std::function<void(std::size_t)> activate
  );

  void setRenderer(Renderer* renderer) { m_renderer = renderer; }

  std::size_t itemCount() const override { return m_filteredIndices.size(); }
  [[nodiscard]] std::unique_ptr<Node> createTile() override;
  void bindTile(Node& tile, std::size_t index, ItemState state) override;
  void onActivate(std::size_t index) override { m_activate(index); }

private:
  float m_scale = 1.0F;
  ClipboardHistory& m_history;
  const std::vector<std::size_t>& m_filteredIndices;
  std::optional<ColorSpec> m_listItemBackground;
  std::function<void(std::size_t)> m_activate;
  Renderer* m_renderer = nullptr;
};
