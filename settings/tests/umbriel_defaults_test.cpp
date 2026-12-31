#include "actions.h"
#include "backends/umbriel/document.h"
#include "core/application_identity.h"
#include "desktop_schema.h"
#include "i18n/i18n.h"
#include "test_check.h"

#include <algorithm>

namespace {
  using namespace pollen;
  using umbriel::Json;

  void environmentOverrides() {
    Model model;
    const auto& field = setting(kEnvironment);
    TEST_CHECK(std::ranges::contains(search("environment variables"), field.id, &SearchHit::settingId));
    const VariableMap base{{"BROWSER", "firefox"}, {"EDITOR", "kate"}};
    const VariableMap saved{{"EDITOR", "micro"}, {"EXTRA", "one=two"}};
    const Json config{{field.id, base}}, overrides{{field.id, saved}};
    const auto inherited = umbriel::readValue(config, field.id, field);
    const auto local = umbriel::readValue(overrides, field.id, field);
    TEST_CHECK(inherited && local && model.state.load(field.id, *inherited, *local));
    const auto* state = model.state.find(field.id);
    TEST_CHECK(state->inherited == ConfigValue{base} && model.get(field) == Value{saved});

    // Reset EDITOR, remove EXTRA and add two literal strings without copying BROWSER into the override.
    VariableMap edited;
    edited["_EMPTY"] = "";
    edited["TEST_2"] = "  a=b '$HOME'\nline two  ";
    TEST_CHECK(model.set(field, edited));
    TEST_CHECK(state->pending() && state->overrideValue);
    const auto patch = encode(*state->overrideValue);
    TEST_CHECK((patch == Json{{"_EMPTY", ""}, {"TEST_2", edited.at("TEST_2")}}));
    auto set = Json::object(), unset = Json::array();
    auto concurrent = overrides;
    concurrent[field.id]["OTHER"] = "kept";
    TEST_CHECK(umbriel::changes(overrides, Json{{field.id, patch}}, concurrent, set, unset));
    TEST_CHECK((set == Json{{"environment._EMPTY", ""}, {"environment.TEST_2", edited.at("TEST_2")}}));
    TEST_CHECK(unset == Json::array({"environment.EDITOR", "environment.EXTRA"}));
    model.state.discard(Storage::Compositor);
    TEST_CHECK(model.get(field) == Value{saved} && !state->pending());
    TEST_CHECK(model.resetPage(field.page) && model.get(field) == field.initial && !state->overrideValue);
    TEST_CHECK(state->inherited == ConfigValue{base});
    model.state.discard(Storage::Compositor);
    TEST_CHECK(model.state.load(field.id, base, base));
    TEST_CHECK(model.set(field, VariableMap{{"BROWSER", "firefox"}}));
    TEST_CHECK((state->overrideValue == ConfigValue{VariableMap{{"BROWSER", "firefox"}}}));
    TEST_CHECK(model.set(field, VariableMap{}) && !state->overrideValue);

    for (const auto* name : {"", "1INVALID", "A.B", "HAS SPACE", "A=B", "DISPLAY", "UMBRIEL_SOCKET"}) {
      auto invalid = base;
      invalid[name] = "test";
      TEST_CHECK(!model.set(field, invalid));
    }
    TEST_CHECK(!umbriel::readValue(Json{{field.id, {{"NOT_TEXT", 1}}}}, field.id, field));
    TEST_CHECK(!model.set(field, VariableMap{{"BROWSER", std::string("a\0b", 3)}, {"EDITOR", "kate"}}));
    TEST_CHECK(model.get(field) == field.initial);
    Model fresh;
    TEST_CHECK(fresh.set(field, saved) && fresh.set(field, VariableMap{}));
    TEST_CHECK(!fresh.changed(field) && !fresh.state.pending(Storage::Compositor));
  }

  std::size_t keybindIndex(const KeybindStore& store, std::string_view keys) {
    const auto& items = store.items();
    const auto it = std::ranges::find(items, keys, &Keybind::trigger);
    TEST_CHECK(it != items.end());
    return static_cast<std::size_t>(it - items.begin());
  }

  void checkScratchpads() {
    Model model;
    Json doc = Json::object();
    const auto base = Json::parse(R"({"keybinds": {
      "Mod+Space":"scratchpad-toggle", "Mod+Shift+Space":"scratchpad-toggle",
      "Mod+Ctrl+Space":"scratchpad-toggle", "Mod+Tab":"scratchpad-toggle"}})");
    TEST_CHECK(umbriel::readKeybinds(model.keybinds, doc, base, "Super"));
    const auto& field = setting("scratchpad[].name");
    const auto& target = setting("window_rule[].default_scratchpad");
    auto& pads = model.collections.at("scratchpads");
    auto& rules = model.collections.at("rules");
    auto& keybinds = model.keybinds;
    const auto& items = model.keybinds.items();
    const auto initial = items.size();
    TEST_CHECK(model.scratchpadTargets() == StringList{"default"});
    TEST_CHECK(!model.set(target, std::string("Missing")));
    rules.add();
    TEST_CHECK(model.set(setting(rules.labelKey), std::string("app")));
    TEST_CHECK(model.set(target, std::string("default")));
    TEST_CHECK(
        keybinds.save({.trigger = "Ctrl+F10", .action = "spawn scratchpad-toggle", .release = "scratchpad-toggle"})
    );
    pads.add();
    TEST_CHECK(!model.set(field, std::string("default")));
    TEST_CHECK(!model.set(field, std::string(" ")));
    TEST_CHECK(model.set(field, std::string("My Notes")));
    TEST_CHECK(model.get(target) == Value{"My Notes"});
    TEST_CHECK(keybinds.local().size() == 5 && items.size() == initial + 1);
    for (const auto* keys : {"Mod+Space", "Mod+Shift+Space", "Mod+Ctrl+Space", "Mod+Tab"}) {
      TEST_CHECK(scratchpadTarget(items[keybindIndex(keybinds, keys)].action) == "My Notes");
    }
    TEST_CHECK(items.front().action == "spawn scratchpad-toggle");
    TEST_CHECK(items.front().release == R"(scratchpad-toggle "My Notes")");
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(doc["keybinds"].size() == 5);
    TEST_CHECK(doc["window_rule"][0]["default_scratchpad"] == "My Notes");
    TEST_CHECK(model.set(field, std::string("Work")));
    TEST_CHECK(items.front().release == "scratchpad-toggle Work");
    pads.add();
    TEST_CHECK(!model.set(field, std::string("Work")));
    TEST_CHECK(model.set(field, std::string("Music")));
    TEST_CHECK(model.get(target) == Value{"Work"});
    TEST_CHECK(!model.resetPage("keybinds"));
    TEST_CHECK(!model.restoreKeybind(keybindIndex(keybinds, "Mod+Space")));
    TEST_CHECK(model.restoreKeybind(keybindIndex(keybinds, "Mod+Space"), "Music"));
    TEST_CHECK(model.scratchpadReferenced("Music"));
    pads.selected = 0;
    TEST_CHECK(!model.removeScratchpad() && !model.removeScratchpad("Work") && !model.removeScratchpad("Missing"));
    TEST_CHECK(model.get(target) == Value{"Work"} && pads.entries.size() == 2);
    TEST_CHECK(model.removeScratchpad("Music") && model.get(target) == Value{"Music"});
    TEST_CHECK(!model.scratchpadReferenced("Work"));
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    TEST_CHECK(umbriel::readKeybinds(model.keybinds, doc, base, "Super"));
    TEST_CHECK(model.get(target) == Value{"Music"});
    TEST_CHECK(model.removeScratchpad() && model.get(target) == Value{"default"});
    TEST_CHECK(keybinds.local().size() == 1 && keybinds.local().front().release == "scratchpad-toggle");
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(!doc.contains("scratchpad"));
    TEST_CHECK(model.resetPage("keybinds") && model.resetPage("rules"));
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
  }

  void checkNamedScratchpads() {
    Model model;
    const auto base = Json::parse(R"({
      "scratchpad":[{"name":"Notes"},{"name":"Music"}],
      "window_rule":[{"default_scratchpad":"Notes"}],
      "keybinds":{"Mod+N":"scratchpad-toggle Notes"}
    })");
    TEST_CHECK(umbriel::readCollections(model.collections, {}, base));
    TEST_CHECK(umbriel::readKeybinds(model.keybinds, {}, base, "Super"));
    TEST_CHECK(model.set(setting("scratchpad[].name"), std::string("Tasks")));
    TEST_CHECK(model.scratchpadReferenced("Tasks") && !model.scratchpadReferenced("Notes"));
    TEST_CHECK(!model.resetPage("scratchpads"));
    TEST_CHECK(model.resetPage("scratchpads", "Notes"));
    TEST_CHECK(model.scratchpadTargets() == StringList({"Notes", "Music"}));
    TEST_CHECK(!model.keybinds.changed() && !model.collections.at("rules").changed());
    TEST_CHECK(model.resetPage("keybinds"));
    TEST_CHECK(model.removeScratchpad("Music") && model.resetPage("rules") && model.resetPage("keybinds"));
    TEST_CHECK(!model.scratchpadReferenced("Notes") && model.scratchpadReferenced("Music"));
    TEST_CHECK(SettingsState::validateScratchpads(model.keybinds, model.collections));
  }

  void checkRulePatterns() {
    using Mode = RulePattern::Mode;
    const std::string app = R"(dev.app+[beta]$)";
    for (auto mode : {Mode::Is, Mode::Contains, Mode::StartsWith, Mode::EndsWith}) {
      const RulePattern pattern{mode, app};
      const auto parsed = RulePattern::parse(pattern.expression());
      TEST_CHECK(parsed.text == app && parsed.mode == mode && parsed.valid());
    }
    TEST_CHECK((RulePattern{Mode::Is, app}.expression() == R"(^dev\.app\+\[beta\]\$$)"));
    TEST_CHECK(RulePattern::parse("^$").mode == Mode::Regex);
    TEST_CHECK(RulePattern::parse("^a|b$").mode == Mode::Regex);
    TEST_CHECK(!RulePattern::parse("[").valid());
    TEST_CHECK(!RulePattern{}.valid());

    Model model;
    auto doc = Json::object();
    model.editRule("rules", {});
    const StringList apps{"^firefox$", "^chromium$"};
    TEST_CHECK(model.set(setting("window_rule[].match.app_id"), apps));
    TEST_CHECK(model.set(setting("window_rule[].match.layout"), StringList{"Scrolling", "Master"}));
    TEST_CHECK(model.set(setting("window_rule[].match.is_focused"), std::string("No")));
    TEST_CHECK(model.set(setting("window_rule[].default_floating_size.width"), 65));
    TEST_CHECK(model.set(setting("window_rule[].default_scrolling_column_order"), std::optional(-2)));
    TEST_CHECK(model.set(setting("window_rule[].title_bar_buttons"), StringList{"Close", "Minimize"}));
    TEST_CHECK(model.set(setting("window_rule[].title_bar_button_glyph_stroke"), 125));
    TEST_CHECK(model.set(setting("window_rule[].border_color_focused"), std::string("#ff8800")));
    const auto fields = model.ruleDraft->entry.fields;
    TEST_CHECK(model.applyRule());
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, {}));
    TEST_CHECK(umbriel::readCollections(model.collections, doc, {}));
    const auto& rules = model.collections.at("rules");
    TEST_CHECK(rules.entries.back().fields == fields && rules.label(rules.selected) == "^firefox$, ^chromium$");
    const auto rule = doc["window_rule"][0];
    TEST_CHECK(rule["match"]["app_id"][1] == "^chromium$" && rule["match"]["layout"][0] == "scrolling");
    TEST_CHECK(rule["match"]["is_focused"] == false && rule["default_floating_size"]["width"] == 0.65);
    TEST_CHECK(rule["title_bar_button_glyph_stroke"] == 1.25 && rule["title_bar_buttons"][0] == "close");
    TEST_CHECK(rule["default_scrolling_column_order"] == -2 && rule["border_color_focused"] == "#ff8800");
    TEST_CHECK(model.resetPage("rules") && umbriel::writeCollections(model.collections, doc, {}) && doc.empty());
  }

  void checkKeybinds() {
    KeybindStore keybinds;
    const auto base = Json::parse(R"({"keybinds":{
      "Mod+Q":{"action":"window-close","repeat":false},
      "Mod+Tab":"scratchpad-toggle",
      "submap[nav], Mod+Q":"window-close"
    }})");
    auto doc = Json::parse(R"({"keybinds":{"Super+Tab":"unbind"}})");
    TEST_CHECK(umbriel::readKeybinds(keybinds, doc, base, "Super"));
    TEST_CHECK(keybinds.items().size() == 2 && keybinds.conflict("Super+Q", {}));
    TEST_CHECK(keybinds.conflict("Mod+Q", "nav") && !keybinds.conflict("Mod+Q", "other"));
    TEST_CHECK(!keybinds.conflict("Mod+Tab", {}));
    auto edit = keybinds.items().front();
    TEST_CHECK(!edit.repeat);
    edit.repeat = true;
    edit.cooldownMs = 80;
    edit.action = "overview-open";
    TEST_CHECK(keybinds.save(edit, 0) && keybinds.items().size() == 2);
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(doc["keybinds"]["Mod+Q"]["repeat"] == true);
    TEST_CHECK(umbriel::readKeybinds(keybinds, doc, base, "Super") && keybinds.items().front() == edit);
    keybinds.remove(0);
    TEST_CHECK(keybinds.save({.trigger = "Mod+Tab", .action = "scratchpad-toggle"}));
    TEST_CHECK(!keybinds.changed());
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(doc.empty());
    TEST_CHECK(keybinds.save({.trigger = "Mod+Q", .action = "window-close", .context = "new"}, 0));
    umbriel::writeKeybinds(keybinds, doc, base);
    TEST_CHECK(doc["keybinds"]["Mod+Q"] == "unbind");
    TEST_CHECK(doc["keybinds"]["submap[new],Mod+Q"] == "window-close");
    TEST_CHECK(keybinds.save({.trigger = "Ctrl+Tab", .action = "window-close"}));
    TEST_CHECK(!keybinds.overlaps("Ctrl").empty());
  }

  void checkRuleDrafts() {
    Model model;
    const auto base = Json::parse(R"({"window_rule":[{"blur":true,"unknown":42},{"opacity":0.751}]})");
    auto doc = Json::object();
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    auto& rules = model.collections.at("rules");
    const auto& app = setting("window_rule[].match.app_id");
    const auto& workspace = setting("window_rule[].default_workspace");
    model.editRule("rules", 0);
    TEST_CHECK(model.set(app, std::string("^firefox$")));
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
    model.ruleDraft.reset();
    model.editRule("rules", {});
    TEST_CHECK(model.set(app, std::string("^firefox$")) && !model.applyRule());
    TEST_CHECK(model.set(workspace, std::string("2")) && model.applyRule());
    TEST_CHECK(rules.entries.size() == 3 && umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(doc["window_rule"][2]["default_workspace"] == 2);
    TEST_CHECK(!doc["window_rule"][2].contains("default_floating"));
    TEST_CHECK(doc["window_rule"][0]["unknown"] == 42 && doc["window_rule"][1]["opacity"] == 0.751);
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    model.editRule("rules", 2);
    model.ruleDraft->entry.resetField(app.id);
    TEST_CHECK(model.set(workspace, std::string("Work")) && model.applyRule());
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(!doc["window_rule"][2].contains("match") && doc["window_rule"][2]["default_workspace"] == "Work");
    const auto& current = setting("window_rule[].match.workspace");
    TEST_CHECK(current.ruleCondition && !current.rulePattern());
    for (const auto& value : {Json("Chat"), Json(3), Json("3")}) {
      doc["window_rule"][2]["match"]["workspace"] = value;
      TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
      model.editRule("rules", 2);
      TEST_CHECK(model.get(current) == Value{value.is_string() ? value.get<std::string>() : "3"});
      TEST_CHECK(model.set(workspace, std::string("Other")) && model.applyRule());
      TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
      TEST_CHECK(doc["window_rule"][2]["match"]["workspace"] == value);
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
      TEST_CHECK(umbriel::readCollections(model.collections, saved, base));
      TEST_CHECK(model.set(setting(prefix + "gap"), std::optional{12}));
      TEST_CHECK(model.set(setting(prefix + "mode"), std::string("Master")));
      TEST_CHECK(umbriel::writeCollections(model.collections, saved, base));
      // Layout keys without a control stay as written.
      auto expected = layout;
      expected["gap"] = 12;
      expected["mode"] = "master";
      TEST_CHECK(saved[kind][0]["layout"] == expected);
    }
  }

  // Saving something else must not copy a list the user only opened a new, empty row in.
  void checkEmptyRows() {
    Model model;
    const auto base = Json::parse(R"({"workspace":[{"name":"web"},{"name":"chat"}]})");
    auto doc = Json::object();
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    auto& rules = model.collections.at("workspace-rules");
    rules.add();
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
    TEST_CHECK(model.set(setting("workspace[].name"), std::string("mail")));
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(doc == Json::parse(R"({"workspace":[{"name":"web"},{"name":"chat"},{"name":"mail"}]})"));
    // A list with its own copy keeps it, even when it matches the base.
    doc = base;
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    rules.add();
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base) && doc == base);
  }

  void checkLayerRules() {
    Model model;
    const auto base = Json::parse(R"({
      "window_rule":[{"blur":true}],
      "layer_rule":[{"match":{"namespace":["^bar$","^menu-"]},"blur":true,"unknown":7},{"dim_behind":0.2}]
    })");
    auto doc = Json::object();
    TEST_CHECK(umbriel::readCollections(model.collections, doc, base));
    const auto& target = setting("layer_rule[].match.namespace");
    const auto& blur = setting("layer_rule[].blur");
    const auto& capture = setting("layer_rule[].block_capture");
    model.editRule("layers", 0);
    TEST_CHECK(model.get(target) == Value(StringList{"^bar$", "^menu-"}));
    TEST_CHECK(model.get(setting("window_rule[].blur")) == Value{"Yes"});
    TEST_CHECK(model.set(blur, std::string("No")));
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base) && doc.empty());
    model.ruleDraft.reset();
    model.editRule("layers", 0);
    TEST_CHECK(model.get(blur) == Value{"Yes"});
    TEST_CHECK(model.set(blur, std::string("Inherit")) && !model.applyRule());
    TEST_CHECK(model.set(capture, std::string("No")) && model.applyRule());
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    auto expected = base["layer_rule"];
    expected[0].erase("blur");
    expected[0]["block_capture"] = false;
    TEST_CHECK(doc.size() == 1 && doc["layer_rule"] == expected);
    model.editRule("layers", {});
    TEST_CHECK(model.set(target, StringList{"^bar$", "^launcher$"}) && !model.applyRule());
    TEST_CHECK(model.set(blur, std::string("Yes")) && model.applyRule());
    TEST_CHECK(umbriel::writeCollections(model.collections, doc, base));
    TEST_CHECK(doc["layer_rule"][2] == Json::parse(R"({"match":{"namespace":["^bar$","^launcher$"]},"blur":true})"));
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadDesktopSchema();
  loadActions(umbrielActions());
  environmentOverrides();
  checkKeybinds();
  checkScratchpads();
  checkNamedScratchpads();
  checkRuleDrafts();
  checkLayoutOverrides();
  checkEmptyRows();
  checkLayerRules();
  checkRulePatterns();
}
