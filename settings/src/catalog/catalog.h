#pragma once

#include "features/keybinds/keybinds.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen {
  enum class Owner { Shell, Compositor, Files, Greeter, Portal, Service };
  using StringList = std::vector<std::string>;
  using Value = std::variant<bool, int, std::string, StringList, std::optional<int>>;
  using Values = std::map<std::string, Value, std::less<>>;

  // Preserve exact config numbers even when the control displays a rounded percentage.
  using NumberList = std::vector<double>;
  using ConfigValue = std::variant<bool, int, double, std::string, StringList, NumberList>;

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
    ChordList,
    Scratchpad
  };
  // Where a choice control gets its options and labels.
  enum class ChoiceSource {
    Fixed,
    Verbatim,
    Palettes,
    Languages,
    SoundThemes,
    IconThemes,
    FrameRates,
    AnimationCurves,
    Outputs,
    DisplayModes,
    Applications
  };
  enum class PathKind { None, Image, Directory, Palette };
  // How a value is laid out in Umbriel's config when it is not a plain scalar.
  enum class WireShape { Scalar, Numbers6, ExtentPresets, AllOrList, StringOrList };

  // How a setting's value maps to Umbriel's config.
  struct UmbrielCodec {
    int scale = 0;                                           // 0: integer; N: config holds value / N as a number.
    std::vector<std::pair<std::string, ConfigValue>> tokens; // Label to config value, before the shared table.
    StringList inheritLabels;                                // Extra labels that remove the key.
    bool raw = false;                                        // Labels are written verbatim.
    WireShape shape = WireShape::Scalar;
    bool emptyInherits = false;          // Empty text removes the key.
    bool emptyAbsent = false;            // An empty config string reads as unset.
    bool scalarParent = false;           // The parent table may hold one number for both.
    std::optional<int> readMin, readMax; // Accepted on read; defaults to the control range.
  };

  // How a setting's value maps to pollen-desktop's config over pollen-desktop-ipc.
  struct DesktopCodec {
    enum class Unit { Native, Percent, Minutes };
    Unit unit = Unit::Native;
    bool stringInt = false;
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
      Avatar = 128,         // Picks the profile picture.
    };
  };

  // Where the model keeps a setting's value.
  enum class Storage { Local, Desktop, Compositor, Motion, Entry, Output, Bar, Dock, Widget, DesktopWidget };

  struct Domain {
    std::string id, icon;
    std::string title() const;
    std::string summary() const;
  };

  enum class UmbrielFields { None, Some, All };
  // A page that replaces the settings list with its own view.
  enum class PageView { Settings, Profile, Rules, Keybinds };
  // A custom block a settings page shows above its settings.
  enum class PageExtra {
    None,
    LayoutPicker,
    DisplayMap,
    WorkspaceOutput,
    AppsHint,
    BarManager,
    DockManager,
    DesktopWidgets,
    GroupedToggles
  };

  struct Page {
    UmbrielFields umbrielFields() const;
    std::string id, domain, icon;
    std::vector<std::string> related;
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

  // A choice that is only allowed while a condition holds.
  struct ChoiceRule {
    std::string choice;
    Condition when;
  };

  struct Setting {
    Setting(std::string key, std::string pageId, std::string groupId, Owner ownedBy, Control kind, Value value);
    std::string id, page, group, keywords;
    Owner owner;
    Control control;
    Value initial;
    std::vector<std::string> choices;
    int minimum = 0, maximum = 100, step = 1;
    std::string unit;
    std::vector<Condition> visibleWhen;
    std::vector<Condition> enabledWhen;
    Storage storage;
    bool ruleCondition = false;
    PathKind path = PathKind::None;
    std::string avoidDir; // A file picker never opens here.
    ChoiceSource source = ChoiceSource::Fixed;
    bool acceptsCustom = false;   // Unknown config strings round-trip as raw text.
    bool workspaceTarget = false; // Text that names a workspace by index or name.
    bool alwaysInRule = false;    // Shown on every rule; cannot be removed from it.
    bool groupToggle = false;     // Becomes its group's header switch.
    bool inverted = false;        // The stored list holds the unchecked options.
    bool listed = true;           // False when a page draws it with a custom view.
    bool scratchpadName = false;  // Renaming retargets scratchpad references.
    std::string widgetsNotice;    // Shows an "edit widgets" action with this notice while on.
    bool bareSummary = false;     // Rule summaries show the value without the title.
    std::string emptyLabelKey;    // Label for the empty choice; default "inherit".
    std::string placeholderKey;
    std::string pairedWith, pairLabelKey; // Shown as one row or summary with this setting.
    std::string inheritsFrom;             // Falls back to this setting while unset.
    std::string fontFamilyFrom;           // Font weight: the family setting it applies to.
    std::string widgetType, widgetKey;
    UmbrielCodec umbriel;
    DesktopCodec desktop;
    std::uint16_t effects = 0;
    std::string maxFrom; // The value may not exceed this setting's value.
    std::vector<ChoiceRule> choiceWhen;

    template <class Self> Self&& effect(this Self&& self, std::uint16_t flags) {
      self.effects |= flags;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& capAt(this Self&& self, std::string other) {
      self.maxFrom = std::move(other);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& allowChoiceWhen(this Self&& self, std::string choice, Condition when) {
      self.choiceWhen.push_back({std::move(choice), std::move(when)});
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

    template <class Self> Self&& emptyInherits(this Self&& self) {
      self.umbriel.emptyInherits = true;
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

    template <class Self> Self&& desktopSync(this Self&& self) {
      self.storage = Storage::Desktop;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopPercent(this Self&& self) {
      self.storage = Storage::Desktop;
      self.desktop.unit = DesktopCodec::Unit::Percent;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopMinutes(this Self&& self) {
      self.storage = Storage::Desktop;
      self.desktop.unit = DesktopCodec::Unit::Minutes;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopStringInt(this Self&& self) {
      self.storage = Storage::Desktop;
      self.desktop.stringInt = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& desktopToken(this Self&& self, std::string label, std::string wire) {
      self.storage = Storage::Desktop;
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

    template <class Self> Self&& headerToggle(this Self&& self) {
      self.groupToggle = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& invert(this Self&& self) {
      self.inverted = true;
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

    template <class Self> Self&& editsWidgets(this Self&& self, std::string noticeKey) {
      self.widgetsNotice = std::move(noticeKey);
      return std::forward<Self>(self);
    }

    template <class Self> Self&& bareInSummary(this Self&& self) {
      self.bareSummary = true;
      return std::forward<Self>(self);
    }

    template <class Self> Self&& emptyLabel(this Self&& self, std::string key) {
      self.emptyLabelKey = std::move(key);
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
      return storage == Storage::Desktop
          || storage == Storage::Motion
          || storage == Storage::Bar
          || storage == Storage::Widget;
    }
    bool persistent() const { return usesDesktop() || usesUmbriel(); }
    bool surface() const { return storage == Storage::Bar || storage == Storage::Dock; }
    bool rulePattern() const { return ruleCondition && control == Control::Text && !workspaceTarget; }

    std::string title() const;
    std::string description() const;

  private:
    std::string m_translationKey;
  };

  std::string optionLabel(std::string_view value);
  StringList optionLabels(const StringList& values);

  struct MockApplication {
    std::string id, name, icon, descriptionKey;
  };
  const std::vector<MockApplication>& applications();
  const MockApplication& application(std::string_view id);

  const std::vector<Domain>& domains();
  const std::vector<Page>& pages();
  const std::vector<Setting>& settings();
  void addCompositorSettings(std::vector<Setting>& out);
  const std::map<std::string, std::string>& soundThemes();
  const std::map<std::string, std::string>& iconThemes();
  void addDesktopSettings(std::vector<Setting>& out);
  const std::vector<Setting>& widgetSettings();
  const std::vector<Setting>& desktopWidgetSettings();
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
