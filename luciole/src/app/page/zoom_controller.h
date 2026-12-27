#pragma once

#include <cstddef>
#include <cstdint>

class PageContext;
struct KeyboardEvent;
struct PointerEvent;
namespace luciole {
  class FileViewAdapter;
  class ViewPreferenceWriter;
  struct BrowserSettings;
} // namespace luciole

// Icon sizes of the page's Grid, List and Column views, and the zoom keys and Ctrl+scroll that change them.
class ZoomController {
public:
  ZoomController(
      PageContext& page, luciole::ViewPreferenceWriter& preferences, luciole::FileViewAdapter& listAdapter,
      luciole::FileViewAdapter& gridAdapter
  );

  void load(const luciole::BrowserSettings& settings);
  // Takes the sizes Settings changed; `force` retakes the ones it did not.
  void applySettings(const luciole::BrowserSettings& before, const luciole::BrowserSettings& settings, bool force);
  // Shows the Grid size a visited folder had, without saving it.
  void showGridSize(int iconSize);

  float gridIconSize() const;
  // Of the List or Column rows, whichever the page shows.
  float rowIconSize() const;
  // The saved row sizes; 0 is the view's default size.
  int listSize() const { return m_listSize; }
  int millerSize() const { return m_millerSize; }

  bool key(const KeyboardEvent& event);
  bool scroll(const PointerEvent& event, std::uint32_t modifiers);

private:
  // The current view's step in its icon sizes.
  int step() const;
  void setStep(int requested);
  void setGridStep(int requested);
  // List and Columns rows; 0 keeps the view's default size.
  void setRowSize(int size);
  void reset();

  PageContext& m_page;
  luciole::ViewPreferenceWriter& m_preferences;
  luciole::FileViewAdapter& m_listAdapter;
  luciole::FileViewAdapter& m_gridAdapter;
  std::size_t m_gridStep = 1;
  int m_listSize = 0;
  int m_millerSize = 0;
  double m_scroll = 0;
};
