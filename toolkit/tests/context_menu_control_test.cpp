#include "core/files/resource_paths.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/text_node.h"
#include "render/text/cairo_glyph_renderer.h"
#include "render/text/cairo_text_renderer.h"
#include "tests/test_check.h"
#include "ui/controls/box.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/palette.h"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <memory>
#include <print>
#include <string>
#include <vector>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
  class MenuRenderer final : public Renderer {
  public:
    MenuRenderer() {
      m_text.initialize(nullptr, nullptr);
      m_glyph.initialize(paths::libraryAssetPath("fonts/pollen-tabler.ttf").string(), nullptr, nullptr);
    }

    TextMetrics measureText(
        std::string_view text, float fontSize, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
        TextEllipsize ellipsize, bool useMarkup
    ) override {
      const auto m = m_text.measure(1.0F, text, fontSize, font, maxWidth, maxLines, align, ellipsize, useMarkup);
      return TextMetrics{
          .width = m.width,
          .left = m.left,
          .right = m.right,
          .top = m.top,
          .bottom = m.bottom,
          .lineCount = m.lineCount,
          .alignOffsetX = m.alignOffsetX
      };
    }

    TextMetrics measureFont(float fontSize, const TextFont& font) override {
      const auto m = m_text.measureFont(1.0F, fontSize, font);
      return TextMetrics{.top = m.top, .bottom = m.bottom};
    }

    void measureTextCursorStops(
        std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets,
        std::vector<float>& outStops, const TextFont& font
    ) override {
      m_text.measureCursorStops(1.0F, text, fontSize, byteOffsets, outStops, font);
    }

    void measureTextCursorStopsWrapped(
        std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets, float maxWidth,
        std::vector<TextCursorStop>& outStops, const TextFont& font
    ) override {
      m_text.measureCursorStopsWrapped(1.0F, text, fontSize, byteOffsets, maxWidth, outStops, font);
    }

    void measureTextCharSpans(
        std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets,
        std::vector<TextCharSpan>& outSpans, const TextFont& font
    ) override {
      m_text.measureCharSpans(1.0F, text, fontSize, byteOffsets, outSpans, font);
    }

    TextMetrics measureGlyph(char32_t codepoint, float fontSize) override {
      const auto metrics = m_glyph.measureGlyph(1.0F, codepoint, fontSize);
      return {
          .width = metrics.width,
          .left = metrics.left,
          .right = metrics.right,
          .top = metrics.top,
          .bottom = metrics.bottom
      };
    }
    TextureManager& textureManager() override { std::abort(); }
    float renderScale() const noexcept override { return 1.0F; }

  private:
    CairoTextRenderer m_text;
    CairoGlyphRenderer m_glyph;
  };

  InputArea& row(ContextMenuControl& menu, std::size_t index) {
    return dynamic_cast<InputArea&>(*menu.children().at(index));
  }
  const RoundedRectStyle& background(ContextMenuControl& menu, std::size_t index) {
    return dynamic_cast<const Box&>(*row(menu, index).children().front()).style();
  }
  std::vector<Label*> labels(ContextMenuControl& menu, std::size_t index) {
    std::vector<Label*> found;
    for (const auto& child : row(menu, index).children()) {
      if (auto* label = dynamic_cast<Label*>(child.get())) {
        found.push_back(label);
      }
    }
    return found;
  }
  void verifyColumns(ContextMenuControl& menu, float gap) {
    for (std::size_t i = 0; i < menu.entryCount(); ++i) {
      const auto text = labels(menu, i);
      if (text.size() == 2) {
        TEST_CHECK(text[0]->x() + text[0]->width() + gap <= text[1]->x() + 1.0F);
        TEST_CHECK(text[1]->x() + text[1]->width() <= row(menu, i).width());
      }
    }
  }
} // namespace

int main() {
  try {
    MenuRenderer renderer;
    Palette colors{};
    colors.onSurface = rgba(0.9F, 0.8F, 0.7F);
    colors.onSurfaceVariant = rgba(0.5F, 0.5F, 0.5F);
    colors.onPrimaryContainer = rgba(0.8F, 0.3F, 0.1F);
    colors.primary = rgba(0.7F, 0.2F, 0.3F);
    colors.primaryContainer = rgba(0.1F, 0.7F, 0.3F);
    colors.secondary = rgba(0.05F, 0.08F, 0.1F);
    colors.secondaryContainer = rgba(0.4F, 0.7F, 0.8F);
    colors.errorContainer = rgba(0.9F, 0.7F, 0.6F);
    colors.onSecondaryContainer = rgba(0.2F, 0.1F, 0.6F);
    colors.error = rgba(0.9F, 0.2F, 0.3F);
    colors.onErrorContainer = rgba(0.3F, 0.05F, 0.1F);
    setPalette(colors);
    const std::string literal = "<b>café & 文件</b>";
    std::vector<ContextMenuControlEntry> entries{
        {.id = 0, .label = "Actions", .header = true},
        {.id = 1, .label = "Move to Trash", .shortcut = "Delete"},
        {.id = 2, .label = "", .separator = true},
        {.id = 3, .label = "Unavailable", .enabled = false, .shortcut = "Ctrl+U"},
        {.id = 4, .label = literal, .shortcut = "Ctrl+Shift+Long shortcut"},
        {.id = 5, .label = "Empty Trash", .shortcut = "Ctrl+Delete", .destructive = true},
        {.id = 6, .label = "Open With", .hasSubmenu = true, .shortcut = "Enter"},
        {.id = 7, .label = "Disabled tail", .enabled = false},
    };
    ContextMenuControl menu;
    menu.setEntries(entries);
    menu.setHighlightedIndex(0);
    TEST_CHECK(menu.highlightedIndex() == 1);
    const float width = ContextMenuControl::preferredWidth(renderer, entries);
    menu.setMenuWidth(width);
    menu.layout(renderer);
    TEST_CHECK(menu.highlightedIndex() == 1);
    verifyColumns(menu, Style::spaceMd);
    const auto literalLabels = labels(menu, 4);
    TEST_CHECK(literalLabels.front()->text() == literal);
    const auto& node = dynamic_cast<const TextNode&>(*literalLabels.front()->children().front());
    TEST_CHECK(!node.useMarkup());
    // The highlight draws as focus only in keyboard modality, however it was set.
    InputDispatcher::notePointerPress();
    menu.setHighlightedIndex(1);
    TEST_CHECK(labels(menu, 1).front()->color() == colors.onSurface);
    TEST_CHECK(labels(menu, 1).at(1)->color() == colors.onSurfaceVariant);
    TEST_CHECK(background(menu, 1).borderWidth == 0.0F);
    const auto disabled = labels(menu, 3);
    TEST_CHECK(disabled.at(0)->color() == colors.onSurface && disabled.at(1)->color() == colors.onSurfaceVariant);
    TEST_CHECK(disabled[0]->opacity() == Style::disabledAlpha && disabled[1]->opacity() == Style::disabledAlpha);
    TEST_CHECK(row(menu, 3).opacity() == 1.0F);
    InputDispatcher::noteKeyPress(XKB_KEY_Down);
    menu.setHighlightedIndex(1);
    TEST_CHECK(labels(menu, 1).front()->color() == colors.onSecondaryContainer);
    TEST_CHECK(labels(menu, 5).front()->color() == colors.error);
    TEST_CHECK(labels(menu, 1).at(1)->color() == colors.onSecondaryContainer);
    TEST_CHECK(background(menu, 1).fill == colors.secondaryContainer);
    TEST_CHECK(background(menu, 1).borderWidth == Style::focusRingWidth);
    TEST_CHECK(labels(menu, 5).at(1)->color() == colors.error);
    // A highlighted destructive row uses the error container pair.
    menu.setHighlightedIndex(5);
    TEST_CHECK(labels(menu, 5).front()->color() == colors.onErrorContainer);
    TEST_CHECK(labels(menu, 5).at(1)->color() == colors.onErrorContainer);
    TEST_CHECK(background(menu, 5).fill == colors.errorContainer);
    menu.setHighlightedIndex(menu.entryCount());
    TEST_CHECK(!menu.activateHighlighted());
    menu.setMenuWidth(width + 20.0F);
    menu.layout(renderer);
    TEST_CHECK(menu.highlightedIndex() == menu.entryCount());
    TEST_CHECK(menu.moveHighlight(1) && menu.highlightedIndex() == 1);
    TEST_CHECK(menu.moveHighlight(-1) && menu.highlightedIndex() == 6);
    menu.setHighlightedIndex(menu.entryCount());
    TEST_CHECK(menu.moveHighlight(-1) && menu.highlightedIndex() == 6);
    menu.setHighlightedIndex(1);
    TEST_CHECK(menu.moveHighlight(1) && menu.highlightedIndex() == 4);
    int activated = -1, submenu = -1;
    menu.setOnActivate([&](const ContextMenuControlEntry& entry) { activated = entry.id; });
    menu.setOnSubmenuOpen([&](const ContextMenuControlEntry& entry, float) { submenu = entry.id; });
    TEST_CHECK(menu.activateHighlighted() && activated == 4);
    menu.setHighlightedIndex(6);
    TEST_CHECK(menu.activateHighlighted() && submenu == 6);
    InputDispatcher dispatcher;
    dispatcher.setSceneRoot(&menu);
    const float x = row(menu, 4).x() + 12.0F;
    const float y = menu.rowTop(4) + 5.0F;
    InputDispatcher::notePointerPress();
    dispatcher.pointerEnter(x, y, 1);
    TEST_CHECK(labels(menu, 4).front()->color() == colors.onSecondaryContainer);
    TEST_CHECK(labels(menu, 4).at(1)->color() == colors.onSecondaryContainer);
    TEST_CHECK(background(menu, 4).fill == colors.secondaryContainer);
    TEST_CHECK(background(menu, 4).borderWidth == 0.0F);
    dispatcher.pointerLeave();
    // A sticky highlight stays the Enter target but no longer looks hovered.
    TEST_CHECK(menu.highlightedIndex() == 4);
    TEST_CHECK(labels(menu, 4).front()->color() == colors.onSurface);
    TEST_CHECK(labels(menu, 4).at(1)->color() == colors.onSurfaceVariant);
    TEST_CHECK(background(menu, 4).fill == resolveColorSpec(clearColorSpec()));
    dispatcher.pointerEnter(x, menu.rowTop(3) + 5.0F, 2);
    TEST_CHECK(menu.highlightedIndex() == 4);
    TEST_CHECK(background(menu, 3).fill == resolveColorSpec(clearColorSpec()));
    dispatcher.pointerLeave();
    menu.setClearHighlightOnLeave(true);
    dispatcher.pointerEnter(x, y, 3);
    dispatcher.pointerLeave();
    TEST_CHECK(menu.highlightedIndex() == menu.entryCount());
    TEST_CHECK(background(menu, 4).fill == resolveColorSpec(clearColorSpec()));
    menu.setContentScale(1.5F);
    menu.setMenuWidth(210.0F);
    menu.layout(renderer);
    verifyColumns(menu, Style::spaceMd * 1.5F);
    TEST_CHECK(menu.highlightedIndex() == menu.entryCount());
    menu.setEntries(
        {{.label = "Heading", .header = true},
         {.label = "", .separator = true},
         {.label = "Disabled", .enabled = false}}
    );
    menu.layout(renderer);
    TEST_CHECK(!menu.moveHighlight(1) && !menu.activateHighlighted());
    menu.setEntries({});
    menu.layout(renderer);
    TEST_CHECK(!menu.moveHighlight(-1) && !menu.activateHighlighted());
    ContextMenuControl longShortcut;
    std::vector<ContextMenuControlEntry> shortLabel{{.label = "A", .shortcut = "Ctrl+Alt+Shift+Long accelerator"}};
    longShortcut.setEntries(shortLabel);
    longShortcut.setMenuWidth(ContextMenuControl::preferredWidth(renderer, shortLabel));
    longShortcut.layout(renderer);
    const auto text = labels(longShortcut, 0);
    const float natural = renderer
                              .measureText(
                                  *shortLabel.front().shortcut, Style::fontSizeCaption, {}, 0.0F, 0, TextAlign::Start,
                                  TextEllipsize::End, false
                              )
                              .width;
    TEST_CHECK(text[1]->width() + 1.0F >= natural);
    std::vector<ContextMenuControlEntry> plainEntries{{.label = "Open"}, {.label = "Save"}};
    std::vector<ContextMenuControlEntry> glyphEntries{
        {.label = "Open", .glyph = "folder-open"},
        {.label = "Save"},
    };
    const float plainWidth = ContextMenuControl::preferredWidth(renderer, plainEntries);
    const float withGlyphWidth = ContextMenuControl::preferredWidth(renderer, glyphEntries);
    TEST_CHECK(withGlyphWidth > plainWidth);
    ContextMenuControl glyphMenu;
    glyphMenu.setEntries(glyphEntries);
    glyphMenu.setMenuWidth(withGlyphWidth);
    glyphMenu.layout(renderer);
    const auto firstLabels = labels(glyphMenu, 0);
    const auto secondLabels = labels(glyphMenu, 1);
    TEST_CHECK(firstLabels.size() == 1 && secondLabels.size() == 1);
    TEST_CHECK(std::abs(firstLabels.front()->x() - secondLabels.front()->x()) < 0.01F);
    std::size_t glyphCount = 0;
    float glyphX = 0.0F;
    for (const auto& child : row(glyphMenu, 0).children()) {
      if (dynamic_cast<Glyph*>(child.get()) != nullptr) {
        ++glyphCount;
        glyphX = child->x();
      }
    }
    TEST_CHECK(glyphCount == 1);
    TEST_CHECK(glyphX < firstLabels.front()->x());
    ContextMenuControl plainMenu;
    plainMenu.setEntries(plainEntries);
    plainMenu.setMenuWidth(plainWidth);
    plainMenu.layout(renderer);
    glyphCount = 0;
    for (const auto& child : row(plainMenu, 0).children()) {
      if (dynamic_cast<Glyph*>(child.get()) != nullptr) {
        ++glyphCount;
      }
    }
    TEST_CHECK(glyphCount == 0);

    // A picker starts at the current choice, even when it follows a group heading.
    const std::vector<ContextMenuControlEntry> choices{
        {.label = "Speakers", .checkmark = true, .toggleState = 0},
        {.label = "USB interface", .header = true},
        {.label = "Headphones", .checkmark = true, .toggleState = 1},
    };
    InputDispatcher::notePointerPress();
    ContextMenuControl picker(ContextMenuVariant::Picker);
    picker.setEntries(choices);
    picker.setContentScale(1.5F);
    picker.layout(renderer);
    TEST_CHECK(picker.highlightedIndex() == 2);
    TEST_CHECK(labels(picker, 2).front()->fontSize() == Style::fontSizeCaption * 1.5F);
    TEST_CHECK(labels(picker, 2).front()->color() == colors.onPrimaryContainer);
    InputDispatcher pickerInput;
    pickerInput.setSceneRoot(&picker);
    pickerInput.pointerEnter(row(picker, 2).x() + 12.0F, picker.rowTop(2) + 5.0F, 4);
    TEST_CHECK(background(picker, 2).fill == colors.primaryContainer);
    TEST_CHECK(background(picker, 2).border == colors.primary);
    TEST_CHECK(background(picker, 2).borderWidth == Style::borderWidth * 1.5F);
    InputDispatcher::noteKeyPress(XKB_KEY_Up);
    picker.setHighlightedIndex(2);
    TEST_CHECK(background(picker, 2).fill == colors.primaryContainer);
    TEST_CHECK(background(picker, 2).border == colors.secondary);
    TEST_CHECK(background(picker, 2).borderWidth == Style::focusRingWidth * 1.5F);
    TEST_CHECK(labels(picker, 2).front()->color() == colors.onPrimaryContainer);
    TEST_CHECK(picker.moveHighlight(-1) && picker.highlightedIndex() == 0);
    TEST_CHECK(labels(picker, 0).front()->color() == colors.onSecondaryContainer);
    TEST_CHECK(labels(picker, 2).front()->color() == colors.onPrimaryContainer);
    TEST_CHECK(background(picker, 2).border == colors.primary);
    pickerInput.pointerLeave();
    TEST_CHECK(background(picker, 2).borderWidth == 0.0F);
    TEST_CHECK(background(picker, 0).borderWidth == Style::focusRingWidth * 1.5F);

    plainMenu.setEntries(choices);
    plainMenu.layout(renderer);
    TEST_CHECK(plainMenu.highlightedIndex() == 0);
    TEST_CHECK(labels(plainMenu, 2).front()->fontSize() == Style::fontSizeCaption);
    TEST_CHECK(labels(plainMenu, 2).front()->color() == colors.onSurface);
    std::println("context menu checks passed");
  } catch (const std::exception& error) {
    std::println(stderr, "context_menu_control_test: {}", error.what());
    return 1;
  }
}
