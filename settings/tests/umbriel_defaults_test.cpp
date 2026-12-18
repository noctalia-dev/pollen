#include "backends/umbriel/document.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <cassert>

namespace {
  using namespace pollen;
  using umbriel::Json;

  std::size_t bindingIndex(const BindingStore& store, std::string_view keys) {
    const auto& items = store.items();
    const auto it = std::ranges::find(items, keys, &Binding::trigger);
    assert(it != items.end());
    return static_cast<std::size_t>(it - items.begin());
  }

  void checkScratchpads() {
    Model model;
    Json doc = Json::object();
    const auto base = Json::parse(R"({"keybinds": {
      "Mod+Space":"scratchpad-toggle", "Mod+Shift+Space":"scratchpad-toggle",
      "Mod+Ctrl+Space":"scratchpad-toggle", "Mod+Tab":"scratchpad-toggle"}})");
    assert(umbriel::readBindings(model.bindings, doc, base, "Super"));
    const auto& field = setting("scratchpad[].name");
    const auto& target = setting("window_rule[].default_scratchpad");
    auto& pads = model.collections.at("scratchpads");
    auto& rules = model.collections.at("rules");
    auto& bindings = model.bindings;
    const auto& items = bindings.items();
    const auto initial = items.size();
    assert(model.scratchpadTargets() == StringList{"default"});
    assert(!model.set(target, std::string("Missing")));
    rules.add();
    assert(model.set(setting(rules.labelKey), std::string("app")));
    assert(model.set(target, std::string("default")));
    assert(bindings.save({.trigger = "Ctrl+F10", .action = "spawn scratchpad-toggle", .release = "scratchpad-toggle"}));
    pads.add();
    assert(!model.set(field, std::string("default")));
    assert(!model.set(field, std::string(" ")));
    assert(model.set(field, std::string("My Notes")));
    assert(model.get(target) == Value{"My Notes"});
    assert(bindings.local().size() == 5 && items.size() == initial + 1);
    for (const auto* keys : {"Mod+Space", "Mod+Shift+Space", "Mod+Ctrl+Space", "Mod+Tab"}) {
      assert(scratchpadTarget(items[bindingIndex(bindings, keys)].action) == "My Notes");
    }
    assert(items.front().action == "spawn scratchpad-toggle");
    assert(items.front().release == R"(scratchpad-toggle "My Notes")");
    umbriel::writeBindings(bindings, doc, base);
    assert(umbriel::writeCollections(model.collections, doc, base));
    assert(doc["keybinds"].size() == 5);
    assert(doc["window_rule"][0]["default_scratchpad"] == "My Notes");
    assert(model.set(field, std::string("Work")));
    assert(items.front().release == "scratchpad-toggle Work");
    pads.add();
    assert(!model.set(field, std::string("Work")));
    assert(model.set(field, std::string("Music")));
    assert(model.get(target) == Value{"Work"});
    assert(!model.resetPage("shortcuts"));
    assert(!model.restoreShortcut(bindingIndex(bindings, "Mod+Space")));
    assert(model.restoreShortcut(bindingIndex(bindings, "Mod+Space"), "Music"));
    assert(model.scratchpadReferenced("Music"));
    pads.selected = 0;
    assert(!model.removeScratchpad() && !model.removeScratchpad("Work") && !model.removeScratchpad("Missing"));
    assert(model.get(target) == Value{"Work"} && pads.entries.size() == 2);
    assert(model.removeScratchpad("Music") && model.get(target) == Value{"Music"});
    assert(!model.scratchpadReferenced("Work"));
    umbriel::writeBindings(bindings, doc, base);
    assert(umbriel::writeCollections(model.collections, doc, base));
    assert(umbriel::readCollections(model.collections, doc, base));
    assert(umbriel::readBindings(model.bindings, doc, base, "Super"));
    assert(model.get(target) == Value{"Music"});
    assert(model.removeScratchpad() && model.get(target) == Value{"default"});
    assert(bindings.local().size() == 1 && bindings.local().front().release == "scratchpad-toggle");
    assert(umbriel::writeCollections(model.collections, doc, base));
    assert(!doc.contains("scratchpad"));
    assert(model.resetPage("shortcuts") && model.resetPage("rules"));
    umbriel::writeBindings(bindings, doc, base);
    assert(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
  }

  void checkNamedScratchpads() {
    Model model;
    const auto base = Json::parse(R"({
      "scratchpad":[{"name":"Notes"},{"name":"Music"}],
      "window_rule":[{"default_scratchpad":"Notes"}],
      "keybinds":{"Mod+N":"scratchpad-toggle Notes"}
    })");
    assert(umbriel::readCollections(model.collections, {}, base));
    assert(umbriel::readBindings(model.bindings, {}, base, "Super"));
    assert(model.set(setting("scratchpad[].name"), std::string("Tasks")));
    assert(model.scratchpadReferenced("Tasks") && !model.scratchpadReferenced("Notes"));
    assert(!model.resetPage("scratchpads"));
    assert(model.resetPage("scratchpads", "Notes"));
    assert(model.scratchpadTargets() == StringList({"Notes", "Music"}));
    assert(!model.bindings.changed() && !model.collections.at("rules").changed());
    assert(model.resetPage("shortcuts"));
    assert(model.removeScratchpad("Music") && model.resetPage("rules") && model.resetPage("shortcuts"));
    assert(!model.scratchpadReferenced("Notes") && model.scratchpadReferenced("Music"));
    assert(model.registry.validate(model.bindings, model.collections));
  }

  void checkRulePatterns() {
    using Mode = RulePattern::Mode;
    const std::string app = R"(dev.app+[beta]$)";
    for (auto mode : {Mode::Is, Mode::Contains, Mode::StartsWith, Mode::EndsWith}) {
      const RulePattern pattern{mode, app};
      const auto parsed = RulePattern::parse(pattern.expression());
      assert(parsed.text == app && parsed.mode == mode && parsed.valid());
    }
    assert((RulePattern{Mode::Is, app}.expression() == R"(^dev\.app\+\[beta\]\$$)"));
    assert(RulePattern::parse("^$").mode == Mode::Regex);
    assert(RulePattern::parse("^a|b$").mode == Mode::Regex);
    assert(!RulePattern::parse("[").valid());
    assert(!RulePattern{}.valid());

    Model model;
    auto doc = Json::object();
    model.editRule("rules", {});
    const StringList apps{"^firefox$", "^chromium$"};
    assert(model.set(setting("window_rule[].match.app_id"), apps));
    assert(model.set(setting("window_rule[].match.layout"), StringList{"Scrolling", "Master"}));
    assert(model.set(setting("window_rule[].match.is_focused"), std::string("No")));
    assert(model.set(setting("window_rule[].default_floating_size.width"), 65));
    assert(model.set(setting("window_rule[].default_scrolling_column_order"), std::optional(-2)));
    assert(model.set(setting("window_rule[].title_bar_buttons"), StringList{"Close", "Minimize"}));
    assert(model.set(setting("window_rule[].title_bar_button_glyph_stroke"), 125));
    assert(model.set(setting("window_rule[].border_color_focused"), std::string("#ff8800")));
    const auto fields = model.ruleDraft->entry.fields;
    assert(model.applyRule());
    assert(umbriel::writeCollections(model.collections, doc, {}));
    assert(umbriel::readCollections(model.collections, doc, {}));
    const auto& rules = model.collections.at("rules");
    assert(rules.entries.back().fields == fields && rules.label(rules.selected) == "^firefox$, ^chromium$");
    const auto rule = doc["window_rule"][0];
    assert(rule["match"]["app_id"][1] == "^chromium$" && rule["match"]["layout"][0] == "scrolling");
    assert(rule["match"]["is_focused"] == false && rule["default_floating_size"]["width"] == 0.65);
    assert(rule["title_bar_button_glyph_stroke"] == 1.25 && rule["title_bar_buttons"][0] == "close");
    assert(rule["default_scrolling_column_order"] == -2 && rule["border_color_focused"] == "#ff8800");
    assert(model.resetPage("rules") && umbriel::writeCollections(model.collections, doc, {}) && doc.empty());
  }

  void checkBindings() {
    BindingStore bindings;
    const auto base = Json::parse(R"({"keybinds":{
      "Mod+Q":{"action":"window-close","repeat":false},
      "Mod+Tab":"scratchpad-toggle",
      "submap[nav], Mod+Q":"window-close"
    }})");
    auto doc = Json::parse(R"({"keybinds":{"Super+Tab":"unbind"}})");
    assert(umbriel::readBindings(bindings, doc, base, "Super"));
    assert(bindings.items().size() == 2 && bindings.conflict("Super+Q", {}));
    assert(bindings.conflict("Mod+Q", "nav") && !bindings.conflict("Mod+Q", "other"));
    assert(!bindings.conflict("Mod+Tab", {}));
    auto edit = bindings.items().front();
    assert(!edit.repeat);
    edit.repeat = true;
    edit.cooldownMs = 80;
    edit.action = "overview-open";
    assert(bindings.save(edit, 0) && bindings.items().size() == 2);
    umbriel::writeBindings(bindings, doc, base);
    assert(doc["keybinds"]["Mod+Q"]["repeat"] == true);
    assert(umbriel::readBindings(bindings, doc, base, "Super") && bindings.items().front() == edit);
    bindings.remove(0);
    assert(bindings.save({.trigger = "Mod+Tab", .action = "scratchpad-toggle"}));
    assert(!bindings.changed());
    umbriel::writeBindings(bindings, doc, base);
    assert(doc.empty());
    assert(bindings.save({.trigger = "Mod+Q", .action = "window-close", .context = "new"}, 0));
    umbriel::writeBindings(bindings, doc, base);
    assert(doc["keybinds"]["Mod+Q"] == "unbind");
    assert(doc["keybinds"]["submap[new],Mod+Q"] == "window-close");
    assert(bindings.save({.trigger = "Ctrl+Tab", .action = "window-close"}));
    assert(!bindings.overlaps("Ctrl").empty());
  }

  void checkRuleDrafts() {
    Model model;
    const auto base = Json::parse(R"({"window_rule":[{"blur":true,"unknown":42},{"opacity":0.751}]})");
    auto doc = Json::object();
    assert(umbriel::readCollections(model.collections, doc, base));
    auto& rules = model.collections.at("rules");
    const auto& app = setting("window_rule[].match.app_id");
    const auto& workspace = setting("window_rule[].default_workspace");
    model.editRule("rules", 0);
    assert(model.set(app, std::string("^firefox$")));
    assert(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
    model.ruleDraft.reset();
    model.editRule("rules", {});
    assert(model.set(app, std::string("^firefox$")) && !model.applyRule());
    assert(model.set(workspace, std::string("2")) && model.applyRule());
    assert(rules.entries.size() == 3 && umbriel::writeCollections(model.collections, doc, base));
    assert(doc["window_rule"][2]["default_workspace"] == 2);
    assert(!doc["window_rule"][2].contains("default_floating"));
    assert(doc["window_rule"][0]["unknown"] == 42 && doc["window_rule"][1]["opacity"] == 0.751);
    assert(umbriel::readCollections(model.collections, doc, base));
    model.editRule("rules", 2);
    model.ruleDraft->entry.resetField(app.id);
    assert(model.set(workspace, std::string("Work")) && model.applyRule());
    assert(umbriel::writeCollections(model.collections, doc, base));
    assert(!doc["window_rule"][2].contains("match") && doc["window_rule"][2]["default_workspace"] == "Work");
    const auto& current = setting("window_rule[].match.workspace");
    assert(current.ruleCondition() && !current.rulePattern());
    for (const auto& value : {Json("Chat"), Json(3), Json("3")}) {
      doc["window_rule"][2]["match"]["workspace"] = value;
      assert(umbriel::readCollections(model.collections, doc, base));
      model.editRule("rules", 2);
      assert(model.get(current) == Value{value.is_string() ? value.get<std::string>() : "3"});
      assert(model.set(workspace, std::string("Other")) && model.applyRule());
      assert(umbriel::writeCollections(model.collections, doc, base));
      assert(doc["window_rule"][2]["match"]["workspace"] == value);
    }
  }

  void checkLayoutOverrides() {
    for (const std::string kind : {"workspace", "scratchpad"}) {
      Model model;
      const auto prefix = kind + "[].layout.";
      const auto layout = Json::parse(R"({
        "tabs":{"wrap_focus":false}, "struts":{"left":-14}, "extent_presets":[0.33333,0.5],
        "new_exits_fullscreen":"all", "stacking":{"drop_zone_actions":{"top":"region"}}
      })");
      auto saved = Json::object();
      Json base;
      base[kind].push_back({{"name", "Chat"}, {"layout", layout}});
      assert(umbriel::readCollections(model.collections, saved, base));
      assert(model.get(prefix + "tabs.wrap_focus") == Value{"No"});
      assert(model.get(prefix + "stacking.drop_zone_actions.top") == Value{"Snap to half"});
      assert(model.get(prefix + "struts.left") == Value{std::optional{-14}});
      assert(std::get<StringList>(model.get(prefix + "new_exits_fullscreen")).size() == 3);
      assert(model.set(setting(prefix + "tabs.wrap_focus"), std::string("Inherit")));
      assert(model.set(setting(prefix + "scrolling.center_focused"), std::string("On overflow")));
      assert(umbriel::writeCollections(model.collections, saved, base));
      auto expected = layout;
      expected.erase("tabs");
      expected["scrolling"]["center_focused"] = "on_overflow";
      assert(saved[kind][0]["layout"] == expected);
    }
  }

  void checkLayerRules() {
    Model model;
    const auto base = Json::parse(R"({
      "window_rule":[{"blur":true}],
      "layer_rule":[{"match":{"namespace":["^bar$","^menu-"]},"blur":true,"unknown":7},{"dim_behind":0.2}]
    })");
    auto doc = Json::object();
    assert(umbriel::readCollections(model.collections, doc, base));
    const auto& target = setting("layer_rule[].match.namespace");
    const auto& blur = setting("layer_rule[].blur");
    const auto& capture = setting("layer_rule[].block_capture");
    model.editRule("layers", 0);
    assert(model.get(target) == Value(StringList{"^bar$", "^menu-"}));
    assert(model.get(setting("window_rule[].blur")) == Value{"Yes"});
    assert(model.set(blur, std::string("No")));
    assert(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
    model.ruleDraft.reset();
    model.editRule("layers", 0);
    assert(model.get(blur) == Value{"Yes"});
    assert(model.set(blur, std::string("Inherit")) && !model.applyRule());
    assert(model.set(capture, std::string("No")) && model.applyRule());
    assert(umbriel::writeCollections(model.collections, doc, base));
    auto expected = base["layer_rule"];
    expected[0].erase("blur");
    expected[0]["block_capture"] = false;
    assert(doc.size() == 1 && doc["layer_rule"] == expected);
    model.editRule("layers", {});
    assert(model.set(target, StringList{"^bar$", "^launcher$"}) && !model.applyRule());
    assert(model.set(blur, std::string("Yes")) && model.applyRule());
    assert(umbriel::writeCollections(model.collections, doc, base));
    assert(doc["layer_rule"][2] == Json::parse(R"({"match":{"namespace":["^bar$","^launcher$"]},"blur":true})"));
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  checkBindings();
  checkScratchpads();
  checkNamedScratchpads();
  checkRuleDrafts();
  checkLayoutOverrides();
  checkLayerRules();
  checkRulePatterns();
}
