#pragma once

#include "bindings.h"
#include "profile.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen {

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
    List
  };
  enum class PathKind { None, Image, Directory, Palette };
  enum class Owner { Shell, Compositor, Files, Greeter, Portal, Service };
  using StringList = std::vector<std::string>;
  using Value = std::variant<bool, int, std::string, StringList, std::optional<int>>;
  using Values = std::map<std::string, Value, std::less<>>;

  struct SurfaceProfile {
    std::string name;
    Values base;
    std::map<std::string, Values, std::less<>> overrides;
    bool operator==(const SurfaceProfile&) const = default;
  };

  struct Domain {
    std::string id, icon;
    std::string title() const;
    std::string summary() const;
  };

  struct Page {
    std::string id, domain, icon;
    std::vector<std::string> related;
    std::string title() const;
    std::string summary() const;
  };

  struct Setting {
    Setting(std::string key, std::string pageId, std::string groupId, Owner source, Control kind, Value value);
    std::string id, page, group, keywords;
    Owner owner;
    Control control;
    Value initial;
    std::vector<std::string> choices;
    int minimum = 0, maximum = 100, step = 1;
    std::string unit;
    PathKind pathKind() const;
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
  void addDesktopSettings(std::vector<Setting>& out);
  const std::vector<Setting>& widgetSettings();
  const std::vector<Setting>& desktopWidgetSettings();
  const Page& page(std::string_view id);
  const Domain& domain(std::string_view id);
  const Setting& setting(std::string_view id);

  struct SearchHit {
    std::string pageId;
    std::string settingId;
    std::string bindingQuery;
  };
  std::vector<SearchHit> search(std::string_view query);

  // Sparse overrides keep unspecified fields at the page's declared defaults.
  struct Collection {
    std::string itemKey, labelKey;
    std::vector<Values> entries;
    std::size_t selected = 0;

    std::string label(std::size_t index) const;
    void add();
    bool remove();
    bool move(int offset);
  };
  using Collections = std::map<std::string, Collection, std::less<>>;
  const Collections& defaultCollections();

  struct DesktopWidget {
    std::string id, type, output = "DP-1";
    int x = 640, y = 360, width = 280, height = 150, rotation = 0;
    bool enabled = true, flipX = false, flipY = false;
    std::map<std::string, Value, std::less<>> settings;
    bool operator==(const DesktopWidget&) const = default;
  };
  class Model {
  public:
    explicit Model(Profile profile = {});
    const Value& get(const Setting& s) const;
    const Value& get(std::string_view id) const;
    bool set(const Setting& s, Value value);
    bool changed(const Setting& s) const;
    bool resetPage(std::string_view pageId);
    std::size_t changedCount(std::string_view pageId = {}) const;

    const std::vector<SurfaceProfile>& bars() const { return m_bars; }
    std::size_t selectedBar() const { return m_bar; }
    void selectBar(std::size_t index);
    bool addBar(std::string name);
    bool renameBar(std::string name);
    bool deleteBar();
    bool moveBar(int offset);
    const SurfaceProfile& surfaceProfile(bool dock) const;
    std::string monitorScope(bool dock) const;
    void selectMonitorScope(bool dock, std::string scope);
    bool addMonitorOverride(bool dock, std::string monitor);
    void removeMonitorOverride(bool dock);
    bool inherited(const Setting& setting) const;
    void resetInherited(const Setting& setting);

    bool moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion);
    std::string widgetType(std::string_view name) const;
    std::string addWidget(std::string type);
    void selectWidget(std::string name) { m_selectedWidget = std::move(name); }
    const std::string& selectedWidget() const { return m_selectedWidget; }
    void resetWidget();
    // A separate draft and confirmed state for each simulated display.
    void selectDisplay(std::size_t index);
    void selectWorkspaceOutput(std::size_t i) {
      if (i < 2) {
        m_workspaceOutput = i;
      }
    }
    std::size_t workspaceOutput() const { return m_workspaceOutput; }
    std::size_t selectedDisplay() const { return m_display; }
    bool displayDirty() const;
    bool displayPreviewing() const { return m_displayBefore.has_value(); }
    bool beginDisplayPreview();
    void keepDisplays();
    void revertDisplays();
    void discardDisplayDraft();
    bool swapDisplays();
    bool reversedDisplays() const { return m_reversed; }

    std::vector<DesktopWidget> desktopWidgets;
    void addDesktopWidget(std::string type);
    void selectDesktopWidget(std::size_t i) { m_selectedDesktopWidget = i; }
    BindingStore bindings;
    Collections collections = defaultCollections();

  private:
    struct Displays {
      Values outputs[2];
      bool reversed = false;
      bool operator==(const Displays&) const = default;
    };
    Values m_values;
    Values m_initialProfile;
    Values m_workspaceOutputs[2];
    std::size_t m_workspaceOutput = 0;
    std::vector<SurfaceProfile> m_bars;
    SurfaceProfile m_dock;
    std::map<std::string, std::string, std::less<>> m_widgetTypes;
    std::map<std::string, Values, std::less<>> m_widgetValues;
    std::string m_selectedWidget;
    std::size_t m_selectedDesktopWidget = 0;
    std::size_t m_bar = 0;
    std::string m_barScope, m_dockScope;
    SurfaceProfile& mutableSurfaceProfile(bool dock);
    static SurfaceProfile defaultSurface(bool dock, std::string name);
    Displays m_confirmed;
    Displays m_draft;
    std::optional<Displays> m_displayBefore;
    std::size_t m_display = 0;
    bool m_reversed = false;
  };

} // namespace pollen
