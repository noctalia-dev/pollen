#pragma once

#include "catalog.h"
#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/drag_drop_controller.h"
#include "wayland/toplevel_surface.h"

#include <functional>
#include <memory>
#include <set>

class Box;
class Button;
class Flex;
class Input;
class Label;
class ScrollView;
class RenderContext;
class TextInputService;
struct zxdg_toplevel_decoration_v1;
struct zwp_keyboard_shortcuts_inhibitor_v1;
struct KeyboardEvent;
struct PointerEvent;

namespace pollen {

  struct Location {
    std::string domain, page;
    bool operator==(const Location&) const = default;
  };

  class SettingsWindow {
  public:
    SettingsWindow(
        WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, std::function<void(bool)> theme
    );
    ~SettingsWindow();
    bool open(std::uint32_t width, std::uint32_t height);
    bool running() const { return m_surface.isRunning(); }
    void startAt(std::string_view pageId);

  private:
    void prepare(bool needsUpdate, bool needsLayout);
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    bool recordingChord() const;
    void syncShortcutRecording();
    void stopShortcutRecording();
    void finishShortcutRecording();
    void shortcutInhibitionUnavailable();
    void navigate(Location location, std::string highlight = {});
    void back();
    void forward();
    void clearSearch();
    void changeQuery(std::string query);
    void rebuildChrome();
    void rebuildBody();
    void updateActions();
    void addDisplayActions(Flex& content);
    void addLayoutPicker(Flex& content);
    void appPicker(Flex& content);
    void beginAppPicker(const Setting& setting);
    void cancelAppPicker();
    void requestBody(bool keepScroll = false);
    void feedback(std::string msg);
    void change(const Setting& s, Value value);
    void synchronizeTheme();
    void previewDisplays();
    void keepDisplays();
    void revertDisplays();
    void home(Flex& content);
    void domainHub(Flex& content);
    void detail(Flex& content);
    void results(Flex& content);
    void addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle);
    void addPageCard(Flex& parent, const Page& page);
    void addSection(Flex& content, const std::vector<const Setting*>& definitions, std::string_view title);
    std::unique_ptr<Node> settingRow(const Setting& s);
    std::unique_ptr<Node> control(const Setting& s);
    void addPreview(Flex& content, std::string_view kind);
    void updatePreview();
    void addDisplayMap(Flex& content);
    void addSurfaceManagement(Flex& content, bool dock);
    void addSurfaceGroups(Flex& content, const Page& page);
    void addListEditor(Flex& content, const Setting& setting);
    void addWidgetSections(Flex& content);
    void addDesktopWidgetEditor(Flex& content);
    void openWidgetPicker(std::string target);
    void closeWidgetPicker();
    void buildWidgetPicker();
    void refreshWidgetPickerResults();
    void selectWidgetType(std::string type);
    void widgetEditor(Flex& content);
    void beginWidgetEditor(std::string name);
    void closeWidgetEditor();
    void addRules(Flex& content);
    void addBindings(Flex& content);
    void bindingEditor(Flex& content);
    void editBinding(std::optional<std::size_t> index);
    void cancelBinding();
    void addRelated(Flex& content, const Page& page);
    bool controlEnabled(const Setting& s) const;

    WaylandConnection& m_wayland;
    RenderContext& m_render;
    TextInputService& m_textInput;
    std::function<void(bool)> m_theme;
    Model m_model;
    AnimationManager m_animations;
    DragDropController m_widgetDrag;
    InputDispatcher m_dispatcher;
    zxdg_toplevel_decoration_v1* m_decoration = nullptr;
    zwp_keyboard_shortcuts_inhibitor_v1* m_shortcutsInhibitor = nullptr;
    bool m_recordingSession = false, m_finishingChord = false;
    std::set<std::uint32_t> m_recordedKeys;
    Timer m_shortcutTimer;
    bool m_serverDecorated = false;
    ToplevelSurface m_surface;
    SelectDropdownPopup m_dropdown;
    std::unique_ptr<Box> m_root;
    Box* m_body = nullptr;
    Box* m_toast = nullptr;
    Box* m_pickerOverlay = nullptr;
    Input* m_pickerSearch = nullptr;
    ScrollView* m_pickerResults = nullptr;
    std::string m_pickerTarget, m_pickerQuery;
    bool m_pickerDirty = false, m_pickerResultsDirty = false;
    std::size_t m_desktopWidgetIndex = 0;
    Label* m_countdown = nullptr;
    Input* m_search = nullptr;
    ScrollView* m_scroll = nullptr;
    Box* m_preview = nullptr;
    Button* m_resetButton = nullptr;
    Node* m_highlightNode = nullptr;
    Location m_location;
    std::vector<Location> m_history{{}};
    std::size_t m_historyIndex = 0;
    bool m_showAdvanced = false;
    std::string m_query, m_highlight, m_message;
    std::string m_previewKind;
    std::string m_appPicker, m_appCandidate;
    std::map<std::string, std::string> m_surfaceGroups;
    std::string m_widgetEditor, m_widgetSection, m_widgetSelection;
    std::string m_listPicker, m_newListItem;
    std::string m_surfaceNameDraft;
    std::string m_bindingGroup = "All", m_bindingFilter;
    std::optional<std::size_t> m_bindingIndex;
    Binding m_bindingDraft;
    bool m_editBinding = false;
    std::string m_actionCategory = "Windows";
    bool m_browseActions = false;
    bool m_addBar = false, m_renameBar = false, m_confirmRemoveBar = false;
    bool m_addMonitor = false;
    std::vector<std::pair<Box*, std::string>> m_layoutPreviews;
    float m_contentWidth = 0, m_bodyWidth = 0, m_bodyHeight = 0;
    float m_restoreScroll = 0;
    std::uint32_t m_width = 0, m_height = 0;
    bool m_chromeDirty = true, m_bodyDirty = true, m_actionsDirty = true, m_previewDirty = false;
    bool m_restoreFocus = false;
    std::size_t m_ruleIndex = 0;
    int m_seconds = 0;
    Timer m_displayTimer;
    Timer m_toastTimer;
  };
} // namespace pollen
