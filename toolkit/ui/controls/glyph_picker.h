#pragma once

#include "ui/controls/flex.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class GlyphGridAdapter;
class Input;
class InputArea;
class Select;
class VirtualGridView;

// Searchable grid of every glyph in the icon font, with a category filter. It has no height of its
// own: the host sizes it, and adds the title and the buttons that apply or drop the choice.
class GlyphPicker : public Flex {
public:
  struct Labels {
    std::string search, allCategories;
    // Names a category from its dash-case ID, such as "e-commerce".
    std::function<std::string(std::string_view id)> category;
  };

  explicit GlyphPicker(const Labels& labels, float scale = 1.0F);
  ~GlyphPicker() override;

  // Selects a glyph and scrolls to it. A name that is not in the grid selects nothing.
  void setGlyph(std::string_view name);
  // Empty while nothing is selected.
  std::string glyph() const;
  // Also fires when a filter hides the selected glyph, which deselects it.
  void setOnGlyphChanged(std::function<void(const std::string&)> callback);

  InputArea* primaryInputArea() const noexcept;

private:
  void applyFilter();
  bool moveSelection(std::uint32_t sym);

  Input* m_search = nullptr;
  Select* m_category = nullptr;
  VirtualGridView* m_grid = nullptr;
  std::unique_ptr<GlyphGridAdapter> m_adapter;
  std::function<void(const std::string&)> m_onGlyphChanged;
};
