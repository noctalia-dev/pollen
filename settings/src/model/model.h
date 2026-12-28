#pragma once

#include "catalog/catalog.h"
#include "model/settings_state.h"
#include "render/text/font_family.h"

#include <array>
#include <set>
#include <string_view>

namespace pollen {
  // The bar's widget sections, in layout order.
  struct BarSlot {
    std::string_view id, icon, titleKey;
  };

  inline constexpr std::array<BarSlot, 3> barSlots{{
      {"bar.start", "layout-align-left", "settings.widgets.start"},
      {"bar.center", "layout-align-center", "settings.widgets.center"},
      {"bar.end", "layout-align-right", "settings.widgets.end"},
  }};

  enum class BarEdit { Saved, Set, Reset, Unsupported };
  using BarFields = std::map<std::string, BarEdit, std::less<>>;

  using MouseActions = std::map<std::string, std::string, std::less<>>;
  struct MouseBinding {
    std::string_view inherited, custom;
    bool reserved = false;
  };
  struct WidgetActions {
    StringList gestures;
    struct Command {
      std::string label, description, arguments;
      bool required = false;
    };
    std::map<std::string, Command, std::less<>> commands;
    struct Type {
      MouseActions defaults;
      StringList reserved;
    };
    std::map<std::string, Type> types;
    std::map<std::string, MouseActions> instances;
    std::map<std::string, std::map<std::string, decltype(instances)>> monitors;
  };

  struct BarWidget {
    std::string type;
    Values values;
    BarFields fields;
    MouseActions fileActions, actions;
    std::set<std::string> actionEdits;
    bool added = false;
    Values fileValues;
    bool canReset() const;
    void resetField(const std::string& id);
    void reset();
    bool operator==(const BarWidget&) const = default;
  };
  using BarWidgets = std::map<std::string, BarWidget, std::less<>>;

  struct BarGroup {
    std::string token;
    StringList members;
    bool enabled = true;
    bool backgroundEnabled = true;
    std::optional<std::string> fill, foreground, border;
    std::optional<double> borderWidth, padding, opacity, radius;
    std::optional<int> spacing, duration, delay;
    bool accordion = false, towardStart = false;
    bool operator==(const BarGroup&) const = default;
  };

  struct BarGroupScope {
    std::vector<BarGroup> groups;
    std::optional<BarEdit> edit;
    bool operator==(const BarGroupScope&) const = default;
  };

  // What a mouse action belongs to: the selected widget, or the parts of the bar no widget covers.
  enum class ActionTarget { Widget, EmptySpace };

  struct SurfaceProfile {
    std::string name;
    Values base;
    std::map<std::string, Values, std::less<>> overrides;
    std::string sourceName;
    bool fromFile = false;
    std::set<std::string> fileMonitors;
    std::map<std::string, std::string> monitorKeys;
    std::map<std::string, StringList, std::less<>> magnifiedDocks;
    MouseActions actions;
    std::map<std::string, BarFields> fields;
    std::map<std::string, BarGroupScope> groups;
    std::map<std::string, BarWidgets> widgets;
    std::map<std::string, BarWidget> emptySpace; // Mouse actions by display. Only the action members apply.
    std::map<std::string, Values> fileValues;
    const Value& value(const std::string& scope, const std::string& id) const;
    const Value* fileValue(const std::string& scope, const std::string& id) const;
    const BarGroupScope& groupsAt(const std::string& scope) const;
    bool operator==(const SurfaceProfile&) const = default;
  };

  std::optional<std::string_view> barWidgetSuffix(std::string_view name, std::string_view type);
  bool barReferencesWidget(const std::vector<SurfaceProfile>& bars, std::string_view name);

  // Sparse overrides keep unspecified fields at the page's declared defaults.
  struct Record {
    Values fields;
    std::optional<std::size_t> source;
    void resetField(const std::string& id) { fields.erase(id); }
    bool operator==(const Record&) const = default;
  };
  struct RulePattern {
    enum class Mode { Is, Contains, StartsWith, EndsWith, Regex };
    Mode mode = Mode::Is;
    std::string text;

    static RulePattern parse(const std::string& expression);
    std::string expression() const;
    bool valid() const;
  };

  struct RuleDraft {
    std::string page;
    std::optional<std::size_t> index;
    Record entry;
  };

  enum class CollectionKind { Generic, WindowRules, LayerRules, Scratchpads };
  // The kind of collection a page edits; Generic when the page has none.
  CollectionKind collectionKind(std::string_view page);

  struct Collection {
    std::string itemKey, addKey, path, labelKey;
    std::vector<Record> entries;
    std::size_t selected = 0;

    std::vector<Record> inherited;
    bool overridden = false;
    CollectionKind kind = CollectionKind::Generic;

    bool changed() const { return overridden || entries != inherited; }
    void reset() {
      entries = inherited;
      selected = 0;
      overridden = false;
    }
    bool canMove(std::size_t index, int offset) const;
    std::string label(std::size_t index) const;
    StringList names(bool useInherited = false) const;
    void add();
    bool remove();
    bool move(int offset);
  };
  const Collections& defaultCollections();

  struct DisplayPosition {
    int x = 0, y = 0;
    bool operator==(const DisplayPosition&) const = default;
  };

  struct DisplayMode {
    std::string resolution, refresh;
    bool operator==(const DisplayMode&) const = default;
  };

  struct Monitor {
    std::string name;
    int width = 0, height = 0;
    std::optional<DisplayPosition> position;
    Values defaults;
    std::string configName;
    std::vector<DisplayMode> modes;
    float scale = 1;
    void setScale(double factor);
    bool operator==(const Monitor&) const = default;
  };

  struct DisplayRect {
    std::size_t index;
    DisplayPosition position;
    int width, height;
    int right() const { return position.x + width; }
    int bottom() const { return position.y + height; }
  };

  bool displaysConnected(const std::vector<DisplayRect>& layout);
  DisplayPosition
  snapDisplay(const std::vector<DisplayRect>& layout, const DisplayRect& moving, DisplayPosition target, int tolerance);

  struct Displays {
    std::vector<Values> outputs;
    std::map<std::size_t, DisplayPosition> positions;
    bool operator==(const Displays&) const = default;
  };

  enum class DisplayTarget { All, Active, Selected };

  class Model {
  public:
    Model();
    const Value& get(const Setting& s) const;
    const Value& get(std::string_view id) const;
    std::string fontFamily(const Setting& field) const;
    bool isVisible(const Setting& s) const;
    bool isEnabled(const Setting& s) const;
    bool hasDependents(std::string_view id) const;
    bool set(const Setting& s, Value value);
    bool setHomeLayout(StringList left, StringList right);
    // Where a pop-up shows, from the setting that follows the active display and its display list.
    DisplayTarget displayTarget(const Setting& follow) const;
    bool setDisplayTarget(const Setting& follow, DisplayTarget target);
    bool setCommunityTemplate(const std::string& id, bool selected, std::string_view approval = {});
    bool supported(const Setting& s) const;
    StringList scratchpadTargets(bool inherited = false) const;
    std::optional<std::string> scratchpadNameError(std::string_view name) const;
    std::optional<std::string> scratchpadKeybindError(const Keybind& keybind) const;
    bool scratchpadReferenced(std::string_view name) const;
    bool removeScratchpad(std::string_view replacement = {});
    bool restoreKeybind(std::size_t index, std::string_view target = {});
    bool changed(const Setting& s) const;
    // Drops the field's own value so it follows the layer below again.
    void resetField(const Setting& s);
    bool resetPage(std::string_view pageId, std::string_view scratchpad = {}, bool umbrielEditable = true);
    void restoreOverrides(const SettingsState::Edits& overrides);
    std::size_t changedCount(std::string_view pageId = {}) const;

    static SurfaceProfile defaultSurface(std::string name);
    // Plugin settings share the storage and save path of bar widgets, keyed by plugin ID.
    void loadBars(std::vector<SurfaceProfile> bars, BarWidgets widgets, BarWidgets plugins = {});
    bool barsPending() const { return m_barsPending; }
    const BarWidgets& barWidgets() const { return m_barWidgets; }
    const BarWidgets& pluginSettings() const { return m_pluginSettings; }
    const std::vector<SurfaceProfile>& bars() const { return m_bars; }
    std::size_t selectedBar() const { return m_bar; }
    void selectBar(std::size_t index);
    bool addBar(std::string name);
    bool renameBar(std::string name);
    bool deleteBar();
    bool moveBar(int offset);
    const SurfaceProfile& surfaceProfile() const { return m_bars.at(m_bar); }
    const std::string& monitorScope() const { return m_barScope; }
    bool canSelectMonitorScope(const std::string& scope) const;
    void selectMonitorScope(std::string scope);
    void removeMonitorOverride();
    bool inherited(const Setting& setting) const;

    bool moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion);
    const BarGroupScope& groups() const;
    const BarGroup* group(std::string_view token) const;
    bool groupWidgets(std::string_view lane, const std::set<std::size_t>& indices, std::string_view token = {});
    bool ungroup(std::string_view lane, std::size_t index, std::optional<std::size_t> member = {});
    BarGroup* editGroup(std::string_view token);
    std::string_view selectWidgetLayout(std::string_view bar, std::string_view name, const std::string& monitor);
    std::string widgetType(std::string_view name) const;
    std::string addWidget(std::string type, std::string choice = {});
    const Value* widgetOverride(std::string_view name, const std::string& id, bool underlying) const;
    void selectWidget(std::string name) { m_selectedWidget = std::move(name); }
    const std::string& selectedWidget() const { return m_selectedWidget; }
    bool canSelectWidgetScope(const std::string& scope) const;
    bool widgetEnabled(std::string_view name) const;
    bool canResetWidget() const;
    void resetWidget();
    std::optional<BarEdit> barEdit(const Setting& field) const;
    WidgetActions widgetActions;
    MouseBinding mouseBinding(std::string_view gesture, ActionTarget target = ActionTarget::Widget) const;
    bool setMouseAction(const std::string& gesture, std::string action, ActionTarget target = ActionTarget::Widget);
    void setMonitors(std::vector<Monitor> monitors);
    const std::vector<Monitor>& monitors() const { return m_monitors; }
    StringList outputNames() const;
    const Displays& displays() const { return m_confirmed; }
    const Displays& displayDraft() const { return m_draft; }
    const std::vector<Values>& workspaceOverrides() const { return m_workspaceOutputs; }
    void loadOutputs(Displays displays, std::vector<Values> workspaces, Displays inherited = {});
    bool setOutput(const Setting& field, Value value);
    const Value& outputValue(const Setting& field) const;
    const Value& outputValueAt(const Setting& field, std::size_t index) const;
    bool displayEnabled(std::size_t index) const;
    bool canDisableDisplay(std::size_t index) const;
    bool setDisplayEnabled(std::size_t index, bool enabled);
    void selectDisplay(std::size_t index);
    void selectWorkspaceOutput(std::size_t i) {
      if (i < m_monitors.size()) {
        m_workspaceOutput = i;
      }
    }
    std::size_t workspaceOutput() const { return m_workspaceOutput; }
    std::size_t selectedDisplay() const { return m_display; }
    bool displayDirty() const;
    bool displayPreviewing() const { return m_previewing; }
    bool beginDisplayPreview();
    void keepDisplays();
    void revertDisplays();
    void discardDisplayDraft();
    std::vector<DisplayRect> displayLayout() const;
    StringList displayChoices(const Setting& field) const;
    bool moveDisplay(std::size_t index, DisplayPosition position);

    KeybindStore keybinds;
    StringList animationCurves;
    SettingsState state;
    struct AppTemplate {
      std::string id, name;
      StringList outputs;
    };
    std::vector<AppTemplate> builtinTemplates;
    text::FontFamilies systemFonts;
    StringList palettes{"Pollen"};
    StringList pluginSources;
    struct WidgetType {
      std::string type, label, icon;
      bool text, iconCapable, actions;
      std::string detailId;
    };
    std::vector<WidgetType> widgetTypes, pluginTypes;
    struct HomeControl {
      std::string id, label, icon;
      bool tile, available;
    };
    std::vector<HomeControl> homeControls;
    static bool isHomeColumn(std::string_view key);
    bool canAddHomeControl(const HomeControl& control) const;
    bool moveHomeControl(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion);
    Collections collections = defaultCollections();
    std::optional<RuleDraft> ruleDraft;
    void editRule(const std::string& page, std::optional<std::size_t> index);
    bool editingRule(const Setting& field) const { return ruleDraft && ruleDraft->page == field.page; }
    bool applyRule();

  private:
    bool matchesConditions(const std::vector<Condition>& conditions) const;
    void applyEffects(const Setting& s);
    void setDisplayOverride(std::size_t index, const Setting& field, Value value);
    bool setTemperature(const Setting& s, const Value& value);
    bool resetWithScratchpads(std::string_view page, std::string_view target);
    void retargetScratchpad(std::string_view from, std::string_view to);
    std::vector<Monitor> m_monitors;
    Values m_values;
    std::vector<Values> m_workspaceOutputs;
    std::size_t m_workspaceOutput = 0;
    std::vector<SurfaceProfile> m_bars;
    BarWidgets m_barWidgets, m_pluginSettings;
    bool m_barsPending = false;
    std::string m_selectedWidget;
    std::size_t m_bar = 0;
    std::string m_barScope;
    std::string_view widgetLane(std::string_view name, const std::string& scope) const;
    const BarWidget* scopedWidget(std::string_view name) const;
    const BarWidget* scopedEmptySpace() const;
    BarWidget& editWidget();
    BarWidget& editWidget(const Setting& field);
    const Value& widgetValue(const Setting& field, bool underlying) const;
    void resetWidgetField(const Setting& field);
    void resetSurfaceField(const Setting& field);
    bool editableScope() const;
    std::vector<BarGroup>& editableGroups();
    Displays m_defaultOutputs;
    Displays m_confirmed;
    Displays m_draft;
    bool m_previewing = false;
    std::size_t m_display = 0;
  };

} // namespace pollen
