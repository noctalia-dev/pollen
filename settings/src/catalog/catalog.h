#pragma once

#include "features/shortcuts/shortcuts.h"
#include "model/registry.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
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

  struct Domain {
    std::string id, icon;
    std::string title() const;
    std::string summary() const;
  };

  enum class UmbrielFields { None, Some, All };

  struct Page {
    UmbrielFields umbrielFields() const;
    std::string id, domain, icon;
    std::vector<std::string> related;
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

  struct Setting {
    Setting(std::string key, std::string pageId, std::string groupId, Owner source, Control kind, Value value);
    std::string id, page, group, keywords;
    Owner owner;
    Control control;
    Value initial;
    std::vector<std::string> choices;
    int minimum = 0, maximum = 100, step = 1;
    std::string unit;
    std::vector<Condition> visibleWhen;
    std::vector<Condition> enabledWhen;

    bool usesUmbriel() const { return owner == Owner::Compositor || id == "accessibility.reduce_motion"; }

    bool globalOverride() const {
      return owner == Owner::Compositor && !id.contains("[]") && !id.starts_with("output.");
    }

    bool ruleCondition() const { return id.contains("[].match."); }

    bool workspaceReference() const {
      return id == "window_rule[].default_workspace" || id == "window_rule[].match.workspace";
    }

    bool rulePattern() const { return ruleCondition() && control == Control::Text && !workspaceReference(); }

    bool commonRuleSetting() const {
      return id == "window_rule[].default_workspace"
          || id == "window_rule[].default_floating"
          || id == "layer_rule[].blur"
          || id == "layer_rule[].block_capture";
    }

    bool animationCurve() const {
      return id.starts_with("animation.") && (id.ends_with(".curve") || id.ends_with(".workspace_curve"));
    }

    bool outputSelector() const {
      return owner == Owner::Compositor
          && control == Control::Choice
          && (id.ends_with(".output") || id.ends_with("_output"));
    }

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

  std::vector<SearchHit>
  search(std::string_view query, const std::vector<Binding>& bindings = {}, bool umbrielEditable = true);

} // namespace pollen
