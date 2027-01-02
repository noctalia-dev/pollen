#pragma once

#include "app/page_host.h"
#include "features/login/login_page.h"
#include "features/pages/layout_picker.h"
#include "features/panels/panel_placer.h"
#include "features/plugins/plugins_page.h"
#include "model/model.h"
#include "render/scene/node.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

class Button;
class Flex;

namespace pollen {
  class AppPicker;
  class BluetoothPage;
  class CalendarAccounts;
  class CollectionEditor;
  class DisplayController;
  class KeybindsEditor;
  class NetworkPage;
  class RulesEditor;
  class SettingControls;
  class SoundPage;
  class TimeSection;
  class UsersPage;
  class WidgetsEditor;

  // The features that fill the pages.
  struct PagesHost {
    SettingControls& controls;
    CollectionEditor& collections;
    AppPicker& appPicker;
    DisplayController& display;
    WidgetsEditor& widgets;
    RulesEditor& rules;
    KeybindsEditor& keybinds;
    CalendarAccounts& calendar;
    NetworkPage& network;
    BluetoothPage& bluetooth;
    SoundPage& sound;
    TimeSection& time;
    UsersPage& users;
  };

  // Builds what the current location shows: a category, one of its pages, or search results.
  class Pages {
  public:
    Pages(PageHost page, PagesHost host);

    // `refreshed` tells that the same page is built again in place.
    void build(Flex& content, bool refreshed);
    // The nodes of the last build are about to go away.
    void forget();
    // Enables the actions that apply to the current values.
    void updateActions();
    void redrawPreviews() {
      m_layouts.redraw();
      m_panels.redraw();
    }
    PluginsPage& plugins() { return m_plugins; }

  private:
    void domainHub(Flex& content);
    void detail(Flex& content, bool refreshed);
    void results(Flex& content);
    void addPageCard(Flex& parent, const Page& page, float width);
    void addInlineSection(Flex& content, const Page& p);
    void addOptions(Flex& content, const Page& p, const std::vector<const Setting*>& fields);
    std::unique_ptr<Button> editModeButton(std::string_view target = {});
    std::unique_ptr<Node> wallpaperRow();
    std::unique_ptr<Node> sharedAppearanceRow();
    std::unique_ptr<Button> resetButton(const Page& p);
    void resetPage(const Page& current, std::string_view target = {});

    PageHost m_page;
    PagesHost m_host;
    LayoutPicker m_layouts;
    PanelPlacer m_panels;
    LoginPage m_login{m_page};
    PluginsPage m_plugins{m_page, m_host.controls};
    std::vector<std::pair<const Page*, Button*>> m_resetButtons;
  };
} // namespace pollen
