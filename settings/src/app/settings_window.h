#pragma once

#include "app/config_sync.h"
#include "app/header.h"
#include "app/navigation.h"
#include "app/notice.h"
#include "app/page_host.h"
#include "app/toast.h"
#include "app/tooltip.h"
#include "app/window.h"
#include "core/files/file_chooser.h"
#include "core/timer_manager.h"
#include "dialogs/dialogs.h"
#include "dialogs/picker_dialog.h"
#include "features/apps/app_picker.h"
#include "features/bluetooth/bluetooth_page.h"
#include "features/calendar/accounts.h"
#include "features/displays/display_controller.h"
#include "features/keybinds/keybinds_editor.h"
#include "features/network/network_page.h"
#include "features/pages/collections.h"
#include "features/pages/home_layout.h"
#include "features/pages/pages.h"
#include "features/rules/rules_editor.h"
#include "features/sound/sound_page.h"
#include "features/time/time_section.h"
#include "features/users/users_page.h"
#include "features/widgets/widgets_editor.h"
#include "model/model.h"
#include "platform/keybind_capture.h"
#include "pollen-desktop-ipc/widget_link.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/drag_drop_controller.h"
#include "ui/palette.h"
#include "ui/setting_controls.h"
#include "wayland/toplevel_surface.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Box;
class Flex;
class ScrollView;
class RenderContext;
class Renderer;
class TextInputService;
struct KeyboardEvent;
struct PointerEvent;

namespace pollen {

  inline constexpr auto kSettingsAppId = "dev.noctalia.Pollen.Settings";

  class SettingsWindow {
  public:
    SettingsWindow(WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme);
    ~SettingsWindow();
    bool open(std::uint32_t width, std::uint32_t height, Location initial);
    void openWidget(desktop::ipc::WidgetLink link);
    void openPlugin(const std::string& id) { m_pages.plugins().openSettings(id); }
    bool running() const { return m_surface.isRunning(); }
    int desktopEventFd() const { return m_config.eventFd(); }
    void processDesktopEvents() { m_config.processEvents(); }
    // Raises the window for a later launch and shows `page` when it names one.
    void present(const std::string& page, const std::string& activationToken);

  private:
    void prepare(bool needsUpdate, bool needsLayout);
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    bool recordingChord() const;
    void navigate(Location location, std::string highlight = {});
    void showLocation();
    void back();
    void forward();
    void clearSearch();
    void changeQuery(std::string query);
    void rebuildChrome();
    void rebuildBody();
    void updateActions();
    std::unique_ptr<Node> appIcon(const apps::Application& app, float size);
    void requestBody(bool keepScroll = false);
    // Shows new service data, unless that would disturb an edit in progress.
    void refreshBody(bool visible);
    // A message with `undo` offers it as a button and stays longer.
    void feedback(const std::string& message = {}, Notice kind = Notice::Info, std::function<void()> undo = {});
    void clearFeedback() { m_toast.clear(); }
    bool canRefreshConfig() const;
    void refreshServices();
    PageExtra visibleExtra() const;
    bool connectionsVisible() const {
      return m_navigation.location().domain == page(desktop::ipc::network::page).domain
          && m_navigation.query().empty()
          && !m_appPicker.isOpen();
    }
    void applyEffects(std::uint16_t effects);
    void updateIconColorScheme();
    PageHost pageHost();

    WaylandConnection& m_wayland;
    RenderContext& m_render;
    TextInputService& m_textInput;
    ThemeCallback m_theme;
    Model m_model;
    Navigation m_navigation;
    ConfigSync m_config;
    AnimationManager m_animations;
    DragDropController m_widgetDrag;
    InputDispatcher m_dispatcher;
    KeybindCapture m_keybindCapture;
    ToplevelSurface m_surface;
    SelectDropdownPopup m_dropdown;
    std::unique_ptr<Box> m_root;
    Box* m_body = nullptr;
    Toast m_toast;
    Tooltip m_tooltip;
    FileChooser m_fileChooser;
    Dialogs m_dialogs;
    PickerDialog m_pickerDialog;

    RulesEditor m_rules;
    DisplayController m_display;
    KeybindsEditor m_keybinds;
    WidgetsEditor m_widgets;
    CalendarAccounts m_calendar;
    NetworkPage m_network;
    TimeSection m_time;
    UsersPage m_users;
    PageLayout m_layout;
    SettingControls m_controls;
    BluetoothPage m_bluetooth;
    SoundPage m_sound;
    HomeLayout m_homeLayout;
    CollectionEditor m_collections;
    AppPicker m_appPicker;
    Pages m_pages;
    Header m_header;
    ScrollView* m_scroll = nullptr;
    float m_bodyWidth = 0, m_bodyHeight = 0;
    float m_restoreScroll = 0;
    std::uint32_t m_width = 0, m_height = 0;
    // What updateIconColorScheme() last applied.
    std::vector<std::string> m_iconColorSchemeRoots;
    Palette m_iconColorSchemePalette{};
    bool m_chromeDirty = true, m_bodyDirty = true, m_actionsDirty = true, m_previewDirty = false;
    bool m_restoreFocus = false;
    Timer m_refreshTimer;
  };
} // namespace pollen
