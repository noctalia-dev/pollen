#pragma once

#include "config/types/theme.h"
#include "pollen-desktop-ipc/community_palettes.h"
#include "ui/controls/color_swatch_preview.h"
#include "ui/controls/virtual_grid_view.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;

namespace pollen::desktop::theme {
  class ThemeService;
}

// The choices of the current palette source, each with its colors. Picking one applies it.
class PalettePicker final : public VirtualGridAdapter {
public:
  PalettePicker(ConfigService& config, pollen::desktop::theme::ThemeService& theme)
      : m_config(config), m_theme(theme) {}

  void setContentScale(float scale) noexcept { m_scale = scale; }
  // Back to the top level. Forgets the last sync, so palette files added since then show up.
  void reset() {
    m_inputs = {};
    m_family.clear();
    m_leftFamily.clear();
  }
  // Loads what the palette source needs. True when the grid has to rebind.
  bool sync(std::string_view query);
  // Translation key of the message shown while there is nothing to pick from.
  [[nodiscard]] const char* statusKey() const;
  [[nodiscard]] std::string currentLabel() const;
  // The entry to scroll to: the family just left, or else the current palette.
  [[nodiscard]] std::size_t anchorIndex() const;
  [[nodiscard]] bool isParentTile(std::size_t index) const {
    return index < m_entries.size() && m_entries[index].kind == Kind::Parent;
  }

  std::size_t itemCount() const override { return m_entries.size(); }
  std::unique_ptr<Node> createTile() override;
  void bindTile(Node& tile, std::size_t index, ItemState state) override;
  std::string itemTooltip(std::size_t index) const override { return m_entries[index].label; }
  void onActivate(std::size_t index) override;

private:
  // Variants of one palette share a family, which opens like a folder.
  enum class Kind : std::uint8_t { Palette, Family, Parent };
  struct Entry {
    Kind kind = Kind::Palette;
    std::string value; // Palette or family name.
    std::string label;
    ColorSwatchPreview preview;
    bool chosen = false;
    std::size_t variants = 0;
  };
  class Tile;
  // What the entries were built from.
  struct Inputs {
    PaletteSource source = PaletteSource::Builtin;
    std::string current;
    std::string query;
    std::string family;
    bool light = false;
    pollen::desktop::ipc::community::State state = pollen::desktop::ipc::community::State::Ready;
    std::size_t loaded = 0;

    bool operator==(const Inputs&) const = default;
  };

  void addPalettes(const std::vector<pollen::desktop::ipc::community::Palette>& palettes);

  ConfigService& m_config;
  pollen::desktop::theme::ThemeService& m_theme;
  Inputs m_inputs;
  std::string m_family; // The open family. Empty at the top level.
  std::string m_leftFamily;
  std::vector<Entry> m_entries;
  float m_scale = 1.0F;
};
