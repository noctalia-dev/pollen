#pragma once

#include "app/notice.h"
#include "backends/desktop/store.h"
#include "backends/umbriel/store.h"
#include "core/files/file_chooser.h"
#include "core/timer_manager.h"
#include "dialogs/color_dialog.h"
#include "dialogs/dialogs.h"
#include "features/apps/associations.h"
#include "features/apps/startup.h"
#include "features/calendar/accounts.h"
#include "features/displays/display_controller.h"
#include "features/keybinds/keybinds_editor.h"
#include "features/network/network_page.h"
#include "features/rules/rules_editor.h"
#include "features/time/time_section.h"
#include "features/users/users_page.h"
#include "features/widgets/widgets_editor.h"
#include "model/model.h"
#include "platform/keybind_capture.h"
#include "pollen-desktop-ipc/client.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/drag_drop_controller.h"
#include "wayland/toplevel_surface.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <variant>
#include <vector>

class Box;
class Button;
class Flex;
class Image;
class Input;
class Label;
class Toggle;
class ScrollView;
class Select;
class RenderContext;
class Renderer;
class TextInputService;
struct zxdg_toplevel_decoration_v1;
struct KeyboardEvent;
struct PointerEvent;

namespace pollen {

  inline constexpr auto kSettingsAppId = "dev.noctalia.Pollen.Settings";

  struct Location {
    std::string domain, page;
    bool operator==(const Location&) const = default;
  };

  class SettingsWindow {
  public:
    // Installs the desktop palette reply when valid, else the bundled palette in the given mode.
    using ThemeCallback = std::function<void(bool light, const nlohmann::json& desktopPalette)>;
    SettingsWindow(WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme);
    ~SettingsWindow();
    bool open(std::uint32_t width, std::uint32_t height, Location initial);
    bool running() const { return m_surface.isRunning(); }
    int desktopEventFd() const { return m_events.fd(); }
    void processDesktopEvents();
    // Raises the window for a later launch and shows `page` when it names one.
    void present(const std::string& page, const std::string& activationToken);

  private:
    void prepare(bool needsUpdate, bool needsLayout);
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    bool recordingChord() const;
    void navigate(Location location, std::string highlight = {});
    void resolveSection(Location& loc, std::string_view highlight);
    void showVisit(std::size_t index);
    void back();
    void forward();
    void clearSearch();
    void changeQuery(std::string query);
    void rebuildChrome();
    void rebuildBody();
    void updateActions();
    void scheduleTooltip(InputArea* area);
    void updateTooltip(Renderer& renderer);
    bool canResetPage(const Page& p) const;
    std::unique_ptr<Button> resetButton(const Page& p);
    void addLayoutPicker(Flex& content, float width);
    void appPicker(Flex& content);
    void beginAppPicker(std::string key, std::string title, Association target);
    std::unique_ptr<Node> appIcon(const apps::Application& app, float size);
    void cancelAppPicker();
    void requestBody(bool keepScroll = false);
    // Shows new service data, unless that would disturb an edit in progress.
    void refreshBody(bool visible);
    // A message with `undo` offers it as a button and stays longer.
    void feedback(const std::string& msg = {}, Notice kind = Notice::Info, std::function<void()> undo = {});
    void clearFeedback();
    void change(const Setting& s, const Value& value);
    enum class Backend { Desktop, Umbriel };
    enum class Operation { Load, Save };
    bool canRefreshConfig() const;
    bool canEditDesktop() const { return !m_desktopFailure && m_desktop.writable(); }
    void refreshConfig(bool desktopOnly = false);
    void desktopChanged();
    void refreshServices();
    bool timeVisible() const { return m_location.page == kRegionTimePage && m_query.empty() && !m_appPicker; }
    bool networkVisible() const;
    bool calendarVisible() const;
    void syncDiscoverability(std::optional<bool> enabled = {});
    void applyConfigRefresh();
    bool syncConfig(Backend backend, Operation operation);
    void applyEffects(std::uint16_t effects);
    void commitSetting(const Setting& field);
    // A backend problem shown at the top of every view.
    struct Problem {
      std::string message;           // Plain text; `backticked` runs show as inline code.
      std::function<void()> retry;   // Shows a Retry button when set.
      std::function<void()> discard; // Shows a Discard button when set.
    };
    std::vector<Problem> problems();
    // Places one error panel listing `problems` and returns its height, 0 when there are none.
    float addProblems(float left, float top, const std::vector<Problem>& problems);
    void domainHub(Flex& content);
    void detail(Flex& content);
    void results(Flex& content);
    void addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle);
    std::unique_ptr<Node> wallpaperRow();
    void addPageCard(Flex& parent, const Page& page, float width);
    void addOptions(Flex& content, const Page& p, const std::vector<const Setting*>& fields);
    // `nested` adds the groups to the card `content` sits on instead of giving each its own.
    void addSections(Flex& content, const std::vector<const Setting*>& all, bool nested = false);
    void addSettingRows(Flex& rows, const std::vector<const Setting*>& fields);
    void markHighlight(Flex& line, const Setting& s);
    std::unique_ptr<Node> settingRow(const Setting& s);
    void addHomeLayout(Flex& block, const Setting& field);
    void saveStartupCommand(const Setting& field, startup::Command command);
    std::unique_ptr<Node> control(const Setting& s);
    void updatePreview();
    // Rebuilds the row or rule field that shows `field`.
    void refreshControl(const Setting& field);
    void setColor(const Setting& field, const std::string& value);
    void openFilePicker(const Setting& field, std::function<void(const std::string&)> choose = {});
    void applyPath(const Setting& field, const std::string& path);
    void addCollection(Flex& content, Collection& collection);
    void addEntryActions(Flex& line, Collection& collection, std::size_t index);
    void resetPage(const Page& current, std::string_view target = {});
    // Saves everything `current` has pending. False when a backend failed.
    bool commitPage(const Page& current);
    void removeKeybind(std::size_t index, std::string_view target = {});
    void removeEntry(Collection& collection, std::string_view target = {});
    std::unique_ptr<Node> scratchpadSelect(
        std::string_view current, float width, bool optional, std::function<void(const std::string&)> onChange
    );
    void addAccount(Flex& sidebar);
    bool controlEnabled(const Setting& s) const;

    WaylandConnection& m_wayland;
    RenderContext& m_render;
    TextInputService& m_textInput;
    ThemeCallback m_theme;
    Model m_model;
    umbriel::Store m_umbriel;
    desktop::Store m_desktop;
    std::optional<Operation> m_desktopFailure, m_umbrielFailure;
    AnimationManager m_animations;
    DragDropController m_widgetDrag;
    InputDispatcher m_dispatcher;
    zxdg_toplevel_decoration_v1* m_decoration = nullptr;
    KeybindCapture m_keybindCapture;
    bool m_serverDecorated = false;
    ToplevelSurface m_surface;
    SelectDropdownPopup m_dropdown;
    std::unique_ptr<Box> m_root;
    Box* m_body = nullptr;
    Flex* m_toast = nullptr;
    Flex* m_tooltip = nullptr;
    Timer m_tooltipTimer;
    bool m_tooltipReady = false;
    FileChooser m_fileChooser;
    Dialogs m_dialogs;
    ColorDialog m_colorDialog;

    RulesEditor m_rules;
    DisplayController m_display;
    KeybindsEditor m_keybinds;
    WidgetsEditor m_widgets;
    CalendarAccounts m_calendar;
    NetworkPage m_network;
    TimeSection m_time;
    UsersPage m_users;
    Image* m_logo = nullptr;
    bool m_logoDirty = true;
    std::unordered_set<std::string_view> m_expandedSections;
    const Page* m_sectionTarget = nullptr;
    Input* m_search = nullptr;
    Button* m_backButton = nullptr;
    std::size_t m_searchBatches = 1;
    ScrollView* m_scroll = nullptr;
    std::vector<std::pair<const Page*, Button*>> m_resetButtons;
    Node* m_highlightNode = nullptr;
    Location m_location;
    struct Visit {
      Location location;
      std::unordered_set<std::string_view> expanded; // As left, for returning from another category.
    };
    std::vector<Visit> m_history;
    std::size_t m_historyIndex = 0;
    std::string m_query, m_highlight, m_message;
    std::optional<apps::Selection> m_appPicker;
    std::string m_listPicker, m_newListItem;
    std::vector<std::pair<Box*, std::string>> m_layoutPreviews;
    float m_contentWidth = 0, m_bodyWidth = 0, m_bodyHeight = 0;
    float m_restoreScroll = 0;
    std::uint32_t m_width = 0, m_height = 0;
    bool m_chromeDirty = true, m_bodyDirty = true, m_actionsDirty = true, m_previewDirty = false;
    bool m_restoreFocus = false;
    desktop::ipc::Subscription m_events;
    bool m_desktopDirty = false;
    Toggle* m_discoverable = nullptr;
    desktop::ipc::RecordingInputs m_recordingInputs;
    Timer m_refreshTimer;
    struct Refresh {
      bool staleUmbriel = false, staleDesktop = false;
      std::optional<umbriel::Store::Snapshot> umbriel;
      std::optional<desktop::Store::Snapshot> desktop;
      std::optional<desktop::ipc::RecordingInputs> inputs;
    };
    std::shared_ptr<Refresh> m_refresh;
    std::jthread m_refreshWorker;
    Timer m_toastTimer;
    Notice m_notice = Notice::Info;
    std::function<void()> m_undo;
  };
} // namespace pollen
