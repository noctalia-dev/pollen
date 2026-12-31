#pragma once

#include "features/keybinds/keybinds.h"
#include "pollen-desktop-ipc/notification_filters.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen {
  enum class Owner { Shell, Compositor, Portal, Service };
  using StringList = std::vector<std::string>;
  using VariableMap = std::map<std::string, std::string, std::less<>>;
  struct Terminal {};
  using Association = std::variant<StringList, Terminal>;
  using NotificationFilters = desktop::ipc::notifications::Filters;
  using Value = std::variant<bool, int, std::string, StringList, std::optional<int>, VariableMap, NotificationFilters>;
  using Values = std::map<std::string, Value, std::less<>>;

  // Preserve exact config numbers even when the control displays a rounded percentage.
  using NumberList = std::vector<double>;
  using ConfigValue =
      std::variant<bool, int, double, std::string, StringList, NumberList, VariableMap, NotificationFilters>;

  enum class Control {
    Toggle,
    Choice,
    Segmented,
    FontFamily,
    FontWeight,
    Range,
    Stepper,
    Length,
    OptionalStepper,
    Color,
    Text,
    Application,
    MultiSelect,
    List,
    Scratchpad
  };
  // Where a choice control gets its options and labels.
  enum class ChoiceSource {
    Fixed,
    Verbatim,
    Palettes,
    CommunityPalettes,
    CustomPalettes,
    RecordingInputs,
    RecordingVideoCodecs,
    Languages,
    SoundThemes,
    IconThemes,
    CursorThemes,
    GtkThemes,
    QtWidgetStyles,
    QtColorSchemes,
    AnimationCurves,
    Outputs,
    DisplayModes,
    Applications
  };
  enum class PathKind { None, Image, Directory, File };
  // How a value is laid out in Umbriel's config when it is not a plain scalar.
  enum class WireShape { Scalar, ExtentPresets, StringOrList };

  // How a setting's value maps to Umbriel's config.
  struct UmbrielCodec {
    int scale = 0;                                           // 0: integer; N: config holds value / N as a number.
    std::vector<std::pair<std::string, ConfigValue>> tokens; // Label to config value, before the shared table.
    StringList inheritLabels;                                // Extra labels that remove the key.
    bool raw = false;                                        // Labels are written verbatim.
    WireShape shape = WireShape::Scalar;
    bool emptyAbsent = false;            // An empty config string reads as unset.
    bool scalarParent = false;           // The parent table may hold one number for both.
    std::optional<int> readMin, readMax; // Accepted on read; defaults to the control range.
  };

  // How a setting's value maps to pollen-desktop's config over pollen-desktop-ipc.
  struct DesktopCodec {
    enum class Unit { Native, Percent, Tenths, Minutes };
    Unit unit = Unit::Native;
    bool normalizedChoices = false;
    std::vector<std::pair<std::string, std::string>> tokens;
  };

  // What else must happen after a setting changes; flags combine with |.
  struct Effect {
    enum : std::uint16_t {
      Rebuild = 1,          // Redraw the page body.
      Theme = 2,            // Reapply the window theme.
      Language = 4,         // Reload translations.
      Font = 8,             // Reload the UI font.
      Chrome = 16,          // Redraw the sidebar and title.
      Preview = 32,         // Redraw live previews.
      KeybindModifier = 64, // Rewrites keybinds that use the Mod key.
    };
  };

  // Where the model keeps a setting's value.
  enum class Storage { Local, AppDefault, Desktop, Compositor, Motion, Entry, Output, Bar, Widget, Plugin };

  struct Domain {
    std::string id, icon;
    std::string title() const;
    std::string summary() const;
  };

  inline constexpr auto kRegionTimePage = "region-time";
  inline constexpr auto kAutostart = "general.autostart";
  inline constexpr auto kNotificationFilters = "notification.filter";
  inline constexpr auto kEnvironment = "environment";
  enum class UmbrielFields { None, Some, All };
  // A page that replaces the settings list with its own view.
  enum class PageView { Settings, Profile, Rules, Keybinds };
  // A custom block a settings page shows above its settings.
  enum class PageExtra {
    None,
    LayoutPicker,
    DisplayMap,
    WorkspaceOutput,
    DefaultApps,
    BarManager,
    DesktopWidgets,
    CalendarAccounts,
    SystemClock,
    Login,
    Sound,
    Network,
    Bluetooth,
    Plugins,
    Panels
  };

  struct Page {
    UmbrielFields umbrielFields() const;
    bool inlineSection() const;
    std::string id, domain, icon;
    bool rebuildOnChange = false; // Any change redraws the page body.
    PageView view = PageView::Settings;
    PageExtra extra = PageExtra::None;
    std::string title() const;
    std::string summary() const;
  };

  struct Condition {
    enum class Op { True, Equal, NotEqual };
    std::string key;
    Op op = Op::True;
    Value value = true;

    static Condition whenTrue(std::string key) { return {.key = std::move(key)}; }

    static Condition equal(std::string key, Value value) {
      return {.key = std::move(key), .op = Op::Equal, .value = std::move(value)};
    }

    static Condition notEqual(std::string key, Value value) {
      return {.key = std::move(key), .op = Op::NotEqual, .value = std::move(value)};
    }
  };

  struct WidgetCondition {
    std::string id;
    StringList values;
    bool nonEmpty;
  };

  struct WidgetField {
    std::string label, description;
    StringList labels, extensions;
    std::vector<WidgetCondition> any, all;
    int divisor = 0;
    bool horizontalOnly = false, secret = false, integerChoice = false, customColor = true, dynamicChoices = false;
    enum class Input { Plain, StringMap, SecretList, Integer, Decimal };
    Input input = Input::Plain;
    std::optional<double> minimum, maximum;
    bool accepts(std::string_view text) const;
  };

  struct Setting {
    Setting(std::string key, std::string pageId, std::string groupId, Owner ownedBy, Control kind, Value value);
    std::string id, page, group, keywords;
    Owner owner;
    Control control;
    Value initial;
    std::vector<std::string> choices;
    Association association;
    std::vector<std::string_view> choiceLabelKeys;
    int minimum = 0, maximum = 100, step = 1;
    // What the control offers when the full range is impractical. Values outside it are still shown.
    std::optional<int> controlMinimum, controlMaximum;
    int percentMaximum = 100; // For a length: minimum and maximum are pixels.
    bool inGuiOnly = false;   // No config key of its own.
    std::string unit;
    std::vector<Condition> visibleWhen;
    std::vector<Condition> hiddenWhen;
    std::vector<Condition> enabledWhen;
    Storage storage;
    bool ruleCondition = false;
    PathKind path = PathKind::None;
    std::string avoidDir; // A file picker never opens here.
    bool glyph = false;   // Text that names an icon.
    ChoiceSource source = ChoiceSource::Fixed;
    bool acceptsCustom = false;   // Unknown config strings round-trip as raw text.
    bool workspaceTarget = false; // Text that names a workspace by index or name.
    bool alwaysInRule = false;    // Shown on every rule; cannot be removed from it.
    bool listed = true;           // False when a page draws it with a custom view.
    bool essential = false;       // Stays visible when the section is collapsed.
    bool scratchpadName = false;  // Renaming retargets scratchpad references.
    bool bareSummary = false;     // Rule summaries show the value without the title.
    std::string placeholderKey;
    std::string pairedWith, pairLabelKey;            // Shown as one row or summary with this setting.
    std::string inheritsFrom;                        // Falls back to this setting while unset.
    std::string fontFamilyFrom;                      // Font weight: the family setting it applies to.
    std::string togglesKey;                          // Adjacent toggles with the same key share a row of buttons.
    std::string displayList;                         // Follows the active display unless this list names others.
    std::string widgetType, widgetKey, sectionLabel; // A plugin setting's type is the plugin ID.
    std::shared_ptr<const WidgetField> widget;
    UmbrielCodec umbriel;
    DesktopCodec desktop;
    std::uint16_t effects = 0;

    template <class Self> Self&& effect(this Self&& self, std::uint16_t flags) {
      self.effects |= flags;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& scale(this Self&& self, int divisor) {
      self.umbriel.scale = divisor;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& token(this Self&& self, std::string label, ConfigValue value) {
      self.umbriel.tokens.emplace_back(std::move(label), std::move(value));
      return std::forward<Self>(self);
    }

    template <class Self> Self&& inheritLabel(this Self&& self, std::string label) {
      self.umbriel.inheritLabels.push_back(std::move(label));
      return std::forward<Self>(self);
    }

    template <class Self> Self&& raw(this Self&& self) {
      self.umbriel.raw = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& shape(this Self&& self, WireShape layout) {
      self.umbriel.shape = layout;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& emptyAbsent(this Self&& self) {
      self.umbriel.emptyAbsent = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& scalarParent(this Self&& self) {
      self.umbriel.scalarParent = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& readRange(this Self&& self, int lo, int hi) {
      self.umbriel.readMin = lo;
      self.umbriel.readMax = hi;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& controlRange(this Self&& self, int lo, int hi) {
      self.controlMinimum = lo;
      self.controlMaximum = hi;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& guiOnly(this Self&& self) {
      self.inGuiOnly = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopPercent(this Self&& self) {
      self.desktop.unit = DesktopCodec::Unit::Percent;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopTenths(this Self&& self) {
      self.desktop.unit = DesktopCodec::Unit::Tenths;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopMinutes(this Self&& self) {
      self.desktop.unit = DesktopCodec::Unit::Minutes;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopChoices(this Self&& self) {
      self.desktop.normalizedChoices = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopToken(this Self&& self, std::string label, std::string wire) {
      self.desktop.tokens.emplace_back(std::move(label), std::move(wire));
      return std::forward<Self>(self);
    }

    template <class Self> Self&& storeIn(this Self&& self, Storage where) {
      self.storage = where;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& withPath(this Self&& self, PathKind kind, std::string avoid = {}) {
      self.path = kind;
      self.avoidDir = std::move(avoid);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& labels(this Self&& self, ChoiceSource from) {
      self.source = from;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& custom(this Self&& self) {
      self.acceptsCustom = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& targetsWorkspace(this Self&& self) {
      self.workspaceTarget = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& inEveryRule(this Self&& self) {
      self.alwaysInRule = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& asEssential(this Self&& self) {
      self.essential = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& unlisted(this Self&& self) {
      self.listed = false;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& namesScratchpad(this Self&& self) {
      self.scratchpadName = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& bareInSummary(this Self&& self) {
      self.bareSummary = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& placeholder(this Self&& self, std::string key) {
      self.placeholderKey = std::move(key);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& pair(this Self&& self, std::string other, std::string labelKey = {}) {
      self.pairedWith = std::move(other);
      self.pairLabelKey = std::move(labelKey);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& inherit(this Self&& self, std::string parent) {
      self.inheritsFrom = std::move(parent);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& weightOf(this Self&& self, std::string family) {
      self.fontFamilyFrom = std::move(family);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& shareRow(this Self&& self, std::string labelKey) {
      self.togglesKey = std::move(labelKey);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& orDisplaysIn(this Self&& self, std::string list) {
      self.displayList = std::move(list);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& showWhen(this Self&& self, std::string key) {
      self.visibleWhen.push_back(Condition::whenTrue(std::move(key)));
      return std::forward<Self>(self);
    }

    template <class Self> Self&& showWhen(this Self&& self, std::string key, Value value) {
      self.visibleWhen.push_back(Condition::equal(std::move(key), std::move(value)));
      return std::forward<Self>(self);
    }

    template <class Self> Self&& showUnless(this Self&& self, std::string key, Value value) {
      self.visibleWhen.push_back(Condition::notEqual(std::move(key), std::move(value)));
      return std::forward<Self>(self);
    }

    bool scalar() const { return storage == Storage::Compositor || storage == Storage::Desktop; }
    bool usesUmbriel() const {
      return storage == Storage::Compositor
          || storage == Storage::Entry
          || storage == Storage::Output
          || storage == Storage::Motion;
    }
    bool usesDesktop() const {
      return storage == Storage::Desktop || storage == Storage::Motion || surface() || widget;
    }
    bool persistent() const { return usesDesktop() || usesUmbriel(); }
    bool placeholder() const { return storage == Storage::Local; }
    bool surface() const { return storage == Storage::Bar; }
    bool rulePattern() const { return ruleCondition && control == Control::Text && !workspaceTarget; }

    std::string title() const;
    std::string description() const;

  private:
    std::string m_translationKey;
  };

  std::string optionLabel(std::string_view value);
  StringList optionLabels(const StringList& values);

  const std::vector<Domain>& domains();
  const std::vector<Page>& pages();
  const std::vector<Setting>& settings();
  // Fills in what the owner of a setting declares. Settings keep their address.
  void defineSettings(const std::function<void(Setting&)>& define);
  void addCompositorSettings(std::vector<Setting>& out);
  const std::map<std::string, std::string>& soundThemes();
  std::map<std::string, std::string> iconThemes(std::string_view selected, std::string_view system);
  void addPaletteSettings(std::vector<Setting>& out);
  void addDesktopSettings(std::vector<Setting>& out);
  std::shared_ptr<const std::vector<Setting>> widgetCatalog();
  const std::vector<Setting>& widgetSettings();
  const Page& page(std::string_view id);
  const Page* findPage(std::string_view id); // nullptr for the hub and search views.
  bool isProfilePage(std::string_view id);
  const Domain& domain(std::string_view id);
  const Setting& setting(std::string_view id);

  struct SearchHit {
    std::string pageId;
    std::string settingId;
    std::string keybindQuery;
  };
  std::vector<SearchHit>
  search(std::string_view query, const std::vector<Keybind>& keybinds = {}, bool umbrielEditable = true);

} // namespace pollen
