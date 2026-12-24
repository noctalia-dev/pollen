#pragma once

#include "render/scene/node.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

class Box;
class Flex;
class ScrollView;

namespace ui {
  class ActionItem;
}

namespace pollen {
  inline constexpr float kFormWidth = 704, kFormHeight = 660;
  // Horizontal padding of an option row. Lines its content up with the text in the search field.
  inline constexpr float kOptionInset = 15;

  // Content with a fixed layout, placed below the header by the caller.
  struct FixedContent {
    std::function<void(Box& dialog)> build;
  };

  // A scrolling form whose changes apply at once.
  struct FormContent {
    std::function<void(ScrollView& body)> fill;
  };

  // A scrolling form that edits a draft. The buttons in its footer apply or drop it.
  struct DraftContent {
    std::function<void(ScrollView& body, Flex& footer)> fill;
  };

  // A search field above a list of options.
  struct OptionContent {
    std::string placeholder, empty;
    // Adds the options matching `query`, at most `limit`, and returns how many match.
    std::function<std::size_t(Flex& list, std::string_view query, std::size_t limit)> fill;
    std::function<void(std::string_view query)> submit;
    std::function<void(Flex& line)> addFilter; // Adds controls beside the search field.
    std::optional<std::size_t> batch;          // Shows this many at first, then more on request.
    float gap = 0;
  };

  struct Dialog {
    std::string glyph, title;
    float width = 620, height = 540; // Upper bounds; content that needs less shrinks the dialog.
    std::variant<FixedContent, FormContent, DraftContent, OptionContent> content;
    std::function<void()> back;            // Returns to the editor this dialog belongs to.
    std::function<void()> submit;          // Runs on Ctrl+Enter.
    std::function<void()> cancel;          // Runs on Escape. Leaves the dialog without any other way to close it.
    std::function<void(Flex&)> addActions; // Adds buttons to the header.
    std::function<void()> beforeRebuild;   // Lets go of controls, or rescues them, before they are destroyed.
    std::function<void()> onClose;

    bool editsDraft() const;
    bool editor() const; // Editors use the page surface and a wider inset.
  };

  std::unique_ptr<Box> dialogFrame(bool editor, float width, float height);
  // Centers a finished dialog over the dimmed window. Clicking outside the dialog runs `dismiss`.
  Box* presentDialog(Node& root, std::unique_ptr<Box> dialog, int zIndex, std::function<void()> dismiss);

  // The footer of an editor whose changes apply on save.
  void addSaveActions(
      Flex& footer, std::string_view label, std::string_view hint, std::function<void()> save,
      std::function<void()> cancel
  );

  std::unique_ptr<ui::ActionItem> optionItem(
      std::string_view title, std::string_view subtitle, std::function<void()> choose, std::string_view tooltip = {},
      std::unique_ptr<Node> leading = nullptr
  );
} // namespace pollen
