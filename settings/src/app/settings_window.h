#pragma once

#include "core/timer_manager.h"
#include "model/model.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/drag_drop_controller.h"
#include "backends/umbriel/store.h"
#include "wayland/toplevel_surface.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <variant>

class Box;
class Button;
class Flex;
class Input;
class Label;
class ScrollView;
class Select;
class RenderContext;
class Renderer;
class TextInputService;
struct zxdg_toplevel_decoration_v1;
struct zwp_keyboard_shortcuts_inhibitor_v1;
struct KeyboardEvent;
struct PointerEvent;

namespace pollen {
  inline constexpr auto settingsAppId = "dev.noctalia.Pollen.Settings";
  enum class Notice { Info, Success, Warning, Error };

  struct Location {
    std::string domain, page;
    bool operator==(const Location&) const = default;
  };

  class SettingsWindow {
  public:
    SettingsWindow(
        WaylandConnection& wayland, RenderContext& render, TextInputService& textInput,
        std::function<void(bool, std::string_view)> theme
    );
    ~SettingsWindow();
    bool open(std::uint32_t width, std::uint32_t height, Location initial);
    bool running() const { return m_surface.isRunning(); }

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
    void feedback(const std::string& msg = {}, Notice kind = Notice::Info);
    void clearFeedback();
    void change(const Setting& s, const Value& value);
    enum class UmbrielOperation { Load, Save };
    bool canRefreshUmbriel() const;
    void refreshUmbriel();
    void applyUmbrielRefresh();
    bool syncUmbriel(UmbrielOperation operation);
    std::string umbrielErrorText(UmbrielOperation operation) const;
    void commitSetting(const Setting& field);
    void addSyncError(
        float left, float top, std::string_view message, std::function<void()> retry,
        std::function<void()> discard = {}
    );
    void synchronizeTheme();
    void synchronizeLanguage();
    void addDisplayConfirmation(Box& dialog);
    void previewDisplays();
    void keepDisplays();
    void revertDisplays(bool timeout = false);
    void finishDisplayPreview(std::string_view messageKey, Notice kind);
    void domainHub(Flex& content);
    void detail(Flex& content);
    void results(Flex& content);
    void addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle);
    void addPageCard(Flex& parent, const Page& page);
    void addSections(Flex& content, const std::vector<const Setting*>& fields);
    void addSettingRows(Flex& rows, const std::vector<const Setting*>& fields);
    std::unique_ptr<Node> settingRow(const Setting& s, const Setting* upper = nullptr);
    std::unique_ptr<Node> control(const Setting& s, const Setting* upper);
    void updatePreview();
    void addDisplayMap(Flex& content);
    void addSurfaceManagement(Flex& content, bool dock);
    void addListEditor(Flex& content, const Setting& setting);
    void addWidgetSections(Flex& content);
    void openWidgetPicker(std::string target);
    bool pickerOpen() const;
    void closePicker();
    void buildPicker(Renderer& renderer);
    void addWidgetPicker(Box& dialog);
    void openFilePicker(const Setting& field);
    void addFilePicker(Box& dialog);
    void browseTo(std::filesystem::path path);
    void applyPath(const Setting& field, const std::string& path);
    std::unique_ptr<Node> pathControl(const Setting& field, float width, bool active);
    void refreshWidgetPickerResults();
    void selectWidgetType(std::string type);
    void widgetEditor(Flex& content);
    void beginWidgetEditor(std::string name);
    void closeWidgetEditor();
    void addCollection(Flex& content, Collection& collection);
    void addEntryActions(Flex& line, Collection& collection, std::size_t index);
    void addRules(Flex& content);
    void editRule(std::optional<std::size_t> index, const Setting* field = nullptr);
    enum class RuleSection { Conditions, Changes };
    void addRuleSection(ScrollView& body, RuleSection kind);
    void openRulePicker(RuleSection section, const Setting* replace = nullptr);
    std::unique_ptr<Flex> ruleField(const Setting& field, bool canReplace, bool onlyCondition);
    std::unique_ptr<Select> ruleTarget(const Setting& field, bool onlyCondition);
    void addPatternRows(Flex& rows, const Setting& field);
    void removeRuleField(const Setting& field);
    void refreshRule(std::string focus = {});
    std::vector<const Setting*>
    ruleOptions(RuleSection section, std::string_view query = {}, std::string_view category = {}) const;
    void returnToRule(const Setting* field = nullptr);
    void saveRule();
    void resetCurrentPage(std::string_view target = {});
    void removeShortcut(std::size_t index, std::string_view target = {});
    void removeEntry(Collection& collection, std::string_view target = {});
    std::unique_ptr<Node> scratchpadSelect(
        std::string_view current, float width, bool optional, std::function<void(const std::string&)> onChange
    );
    struct ScratchpadPrompt {
      std::string message, confirm;
      StringList targets;
      std::function<void(std::string_view)> accept;
      std::size_t selected = 0;
    };
    void chooseScratchpad(ScratchpadPrompt prompt);
    void addScratchpadPicker(Box& dialog);
    void addProfile(Flex& content);
    void addAccount(Box& sidebar, float width);
    std::unique_ptr<Box> avatar(float size, std::string_view portrait);
    void updateIdentity();
    void changeFont();
    void addBindings(Flex& content);
    void editBinding(std::optional<std::size_t> index);
    void addEditor(Box& dialog, Renderer& renderer);
    void addBindingFields(ScrollView& body, float width);
    void addBindingEditor(ScrollView& body, float width);
    enum class SubmapField { Active, After, Action };
    void addSubmapChoice(Flex& line, SubmapField field, std::string& value);
    void saveBinding();
    bool browsingActions() const;
    void addOptionPicker(Box& dialog, Renderer& renderer);
    void refreshOptionResults();
    void returnToBinding(const ActionInfo* action = nullptr);
    void addRelated(Flex& content, const Page& page);
    bool controlEnabled(const Setting& s) const;

    WaylandConnection& m_wayland;
    RenderContext& m_render;
    TextInputService& m_textInput;
    std::function<void(bool, std::string_view)> m_theme;
    Model m_model;
    umbriel::Store m_umbriel;
    std::optional<UmbrielOperation> m_umbrielFailure;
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
    Flex* m_toast = nullptr;
    Box* m_pickerOverlay = nullptr;
    Input* m_pickerSearch = nullptr;
    ScrollView* m_pickerResults = nullptr;
    struct FilePicker {
      const Setting* field = nullptr;
      std::filesystem::path directory;
      bool hidden = false;
      std::string error;
    };
    struct WidgetPicker {
      std::string target;
    };
    struct DisplayPreviewModal {};
    struct RuleModal {
      std::optional<RuleSection> picker;
    };
    struct BindingModal {
      enum class View { Shortcut, Text, PressActions, ReleaseActions };
      View view = View::Shortcut;
      bool browsingActions() const { return view == View::PressActions || view == View::ReleaseActions; }
      bool editing() const { return view == View::Shortcut || view == View::Text; }
    };
    using Modal = std::variant<
        std::monostate,
        WidgetPicker,
        FilePicker,
        ScratchpadPrompt,
        DisplayPreviewModal,
        RuleModal,
        BindingModal>;
    Modal m_modal;
    FilePicker* activeFiles() { return std::get_if<FilePicker>(&m_modal); }
    const FilePicker* activeFiles() const { return std::get_if<FilePicker>(&m_modal); }
    ScratchpadPrompt* activeScratchpadPrompt() { return std::get_if<ScratchpadPrompt>(&m_modal); }
    const ScratchpadPrompt* activeScratchpadPrompt() const { return std::get_if<ScratchpadPrompt>(&m_modal); }
    WidgetPicker* activeWidgetPicker() { return std::get_if<WidgetPicker>(&m_modal); }
    const WidgetPicker* activeWidgetPicker() const { return std::get_if<WidgetPicker>(&m_modal); }
    RuleModal* activeRuleModal() { return std::get_if<RuleModal>(&m_modal); }
    const RuleModal* activeRuleModal() const { return std::get_if<RuleModal>(&m_modal); }
    std::optional<RuleSection> activeRulePicker() const {
      const auto* modal = activeRuleModal();
      return modal ? modal->picker : std::nullopt;
    }
    BindingModal* activeBinding() { return std::get_if<BindingModal>(&m_modal); }
    const BindingModal* activeBinding() const { return std::get_if<BindingModal>(&m_modal); }
    struct RuleState {
      std::vector<const Setting*> fields;
      const Setting* replaceField = nullptr;
      std::map<std::string, std::vector<RulePattern>> patterns;
      StringList targets;
      bool manualTarget = false;
      std::string category;
      float scroll = 0;
    };
    struct DisplayState {
      Label* countdown = nullptr;
      int seconds = 0;
      std::chrono::steady_clock::time_point deadline;
      Timer timer;
    };
    struct BindingState {
      std::string group = "All";
      std::string filter;
      std::optional<std::size_t> index;
      Binding draft;
      bool showAdvanced = false;
      std::string actionCategory;
    };
    struct WidgetState {
      std::string editor;
      std::string selection;
      std::string surfaceNameDraft;
      bool addBar = false;
      bool renameBar = false;
      bool confirmRemoveBar = false;
      bool addMonitor = false;
    };
    RuleState m_rules;
    DisplayState m_display;
    BindingState m_bindings;
    WidgetState m_widgets;
    std::string m_pickerQuery;
    bool m_pickerDirty = false, m_pickerResultsDirty = false;
    Input* m_search = nullptr;
    Button* m_backButton = nullptr;
    std::size_t m_searchBatches = 1;
    ScrollView* m_scroll = nullptr;
    Button* m_resetButton = nullptr;
    Node* m_highlightNode = nullptr;
    Location m_location;
    std::vector<Location> m_history;
    std::size_t m_historyIndex = 0;
    std::string m_query, m_highlight, m_message;
    std::string m_appPicker, m_appCandidate;
    std::map<std::string, std::set<std::string>> m_expandedGroups;
    bool m_expandAllGroups = false;
    std::string m_listPicker, m_newListItem;
    std::string m_pickerFocus;
    bool editingBinding() const {
      const auto* modal = activeBinding();
      return modal && modal->editing();
    }
    std::vector<std::pair<Box*, std::string>> m_layoutPreviews;
    float m_contentWidth = 0, m_bodyWidth = 0, m_bodyHeight = 0;
    float m_restoreScroll = 0;
    std::uint32_t m_width = 0, m_height = 0;
    bool m_chromeDirty = true, m_bodyDirty = true, m_actionsDirty = true, m_previewDirty = false;
    bool m_restoreFocus = false;
    Label* m_sidebarName = nullptr;
    Label* m_profileName = nullptr;
    Node* m_sidebarAvatar = nullptr;
    Node* m_profileAvatar = nullptr;
    Node* m_initialsAvatar = nullptr;
    std::string m_failedPhoto;
    Timer m_refreshTimer;
    struct Refresh {
      bool stale = false;
      std::optional<umbriel::Store::Snapshot> ready;
    };
    std::shared_ptr<Refresh> m_refresh;
    std::jthread m_refreshWorker;
    Timer m_toastTimer;
    Notice m_notice = Notice::Info;
  };
} // namespace pollen
