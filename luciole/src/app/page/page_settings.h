#pragma once

#include "config/settings.h"
#include "core/timer_manager.h"

#include <utility>

class ArchiveController;
class DetailsHeaderController;
class FileKeyboardController;
class FilePane;
class FolderViewController;
class OperationsController;
class PageContext;
class RecentController;
class SettingsController;
class SidebarController;
class ToolbarController;
class ViewController;
class ZoomController;
namespace luciole {
  class BrowserController;
  class FileLauncher;
  class FileViewAdapter;
  class MillerColumns;
  class PreviewService;
  class TerminalLauncher;
  class ThumbnailService;
  class ViewPreferenceWriter;
} // namespace luciole

// The browser settings a page uses. Hands changes to the features they concern, and refreshes relative dates while
// the page is shown.
class PageSettings {
public:
  struct Services {
    luciole::BrowserController& browser;
    luciole::MillerColumns& miller;
    luciole::FileViewAdapter& listAdapter;
    luciole::FileViewAdapter& gridAdapter;
    luciole::FileLauncher& launcher;
    luciole::PreviewService& preview;
    luciole::TerminalLauncher& terminal;
    luciole::ThumbnailService& thumbnails;
  };
  // The features that keep settings of their own. The page owns them.
  struct Features {
    ArchiveController& archive;
    SettingsController& dialog;
    FolderViewController& folderView;
    DetailsHeaderController& header;
    FileKeyboardController& keys;
    OperationsController& operations;
    FilePane& pane;
    RecentController& recent;
    SidebarController& sidebar;
    ToolbarController& toolbar;
    ViewController& view;
    ZoomController& zoom;
  };
  PageSettings(
      PageContext& page, luciole::ViewPreferenceWriter& preferences, luciole::BrowserSettings initial,
      Services services, Features features
  )
      : m_page(page), m_preferences(preferences), m_value(std::move(initial)), m_services(services),
        m_features(features) {}

  const luciole::BrowserSettings& value() const { return m_value; }
  // Sets up a new page. `initial` can differ from the saved settings: a new tab starts from the look of another one.
  void load(const luciole::BrowserSettings& initial);
  // Applies changed settings; `force` reapplies fields that did not change. False when there was nothing to do.
  bool apply(const luciole::BrowserSettings& settings, bool force);
  // The settings a new tab starts from: the saved ones with this page's look.
  luciole::BrowserSettings look() const;

  // The preview preference of this window kind: file picker windows remember theirs separately.
  bool previewEnabled() const;
  void togglePreview();
  void savePreviewWidth(int width);

  // The page was shown or hidden.
  void syncClock();

private:
  template <typename Apply> void forEachBrowser(Apply apply);

  PageContext& m_page;
  luciole::ViewPreferenceWriter& m_preferences;
  luciole::BrowserSettings m_value;
  Services m_services;
  Features m_features;
  Timer m_clock;
};
