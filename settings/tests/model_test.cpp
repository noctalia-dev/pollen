#include "catalog.h"

#include <cassert>
#include <set>

using namespace pollen;

int main() {
  std::set<std::string> ids;
  for (const auto& s : settings()) {
    assert(ids.insert(s.id).second);
    assert(!page(s.page).title.empty());
    if (s.control == Control::Choice || s.control == Control::Application) {
      assert(!s.choices.empty());
    }
    if (s.control == Control::Application) {
      for (const auto& app : s.choices) {
        assert(!application(app).name.empty());
      }
    }
  }
  for (const auto& p : pages()) {
    assert(!domain(p.domain).title.empty());
    for (const auto& related : p.related) {
      assert(!page(related).title.empty());
    }
  }
  Model m;
  for (const auto& s : settings()) {
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const auto value = std::get<int>(s.initial);
      assert(value >= s.minimum && value <= s.maximum && s.step > 0);
    }
  }
  m.addDesktopWidget("clock");
  assert(m.desktopWidgets.size() == 1);
  m.addDesktopWidget("clock");
  assert(m.desktopWidgets[0].id != m.desktopWidgets[1].id);
  m.selectDesktopWidget(1);
  assert(m.resetPage("desktop-widgets"));
  assert(m.desktopWidgets.empty());
  assert(m.changedCount() == 0);
  assert(m.set(setting("layout.mode"), std::string("Master")));
  assert(std::get<std::string>(m.get("layout.mode")) == "Master");
  assert(m.changedCount("layout") == 1);
  assert(!m.set(setting("layout.mode"), std::string("Bogus")));
  assert(!m.set(setting("layout.gap"), -1));
  m.resetPage("layout");
  assert(m.changedCount() == 0);
  assert(m.bindings.items().size() == 73);
  assert(canonicalTrigger("Mod+Shift+1") == canonicalTrigger("Shift+Super+1"));
  assert(!canonicalTrigger("WheelDown"));
  assert(canonicalTrigger("Mod+WheelDown"));
  assert(canonicalTrigger("Mod"));
  Binding binding{.trigger = "Mod+Q", .action = "window-close", .release = {}, .context = {}, .nextSubmap = {}};
  assert(m.bindings.validate(binding));
  binding.trigger = "Ctrl+Alt+F12";
  assert(m.bindings.save(binding));
  assert(m.bindings.items().size() == 74);
  m.bindings.remove(73);
  assert(m.bindings.items().size() == 73);
  assert(!m.set(setting("defaults.browser"), std::string("kitty.desktop")));
  assert(m.set(setting("defaults.browser"), std::string("chromium.desktop")));
  m.resetPage("apps");
  assert(m.changedCount() == 0);
  assert(setting("bar.auto_hide_delay_ms").control == Control::Stepper);
  assert(setting("bar.margin_ends").control == Control::Length);
  assert(setting("dock.auto_hide_reveal_delay_ms").control == Control::Stepper);
  assert(m.moveWidget("bar.start", 0, "bar.center", 1));
  assert(std::get<StringList>(m.get("bar.center")).back() == "launcher");
  assert(std::get<StringList>(m.get("bar.start")).size() == 2);
  assert(m.moveWidget("bar.center", 1, "bar.start", 0));
  assert(std::get<StringList>(m.get("bar.start")).front() == "launcher");
  assert(m.addBar("secondary"));
  assert(m.addMonitorOverride(false, "DP-1"));
  assert(m.inherited(setting("bar.thickness")));
  assert(m.set(setting("bar.thickness"), 45));
  assert(!m.inherited(setting("bar.thickness")));
  m.selectMonitorScope(false, "");
  assert(std::get<int>(m.get("bar.thickness")) == 34);
  m.selectMonitorScope(false, "DP-1");
  assert(std::get<int>(m.get("bar.thickness")) == 45);
  m.resetInherited(setting("bar.thickness"));
  assert(std::get<int>(m.get("bar.thickness")) == 34);
  m.removeMonitorOverride(false);
  m.deleteBar();
  assert(m.set(setting("accessibility.reduce_motion"), true));
  assert(!std::get<bool>(m.get("shell.animation.enabled")));
  assert(!std::get<bool>(m.get("animation.enabled")));
  m.resetPage("accessibility");
  assert(m.changedCount() == 0);
  assert(!m.displayDirty());
  m.selectWorkspaceOutput(0);
  assert(m.set(setting("output.workspaces"), std::string("Fixed count")));
  assert(m.set(setting("output.workspaces.count"), 5));
  m.selectWorkspaceOutput(1);
  assert(std::get<std::string>(m.get("output.workspaces")) == "Dynamic");
  m.selectWorkspaceOutput(0);
  assert(std::get<int>(m.get("output.workspaces.count")) == 5);
  m.resetPage("workspaces");
  m.selectDisplay(1);
  assert(std::get<std::string>(m.get("output.scale")) == "125%");
  assert(m.set(setting("output.scale"), std::string("150%")));
  m.selectDisplay(0);
  assert(std::get<std::string>(m.get("output.scale")) == "100%");
  assert(m.swapDisplays());
  assert(m.beginDisplayPreview());
  assert(m.displayPreviewing());
  assert(!m.set(setting("output.scale"), std::string("200%")));
  m.revertDisplays();
  assert(!m.reversedDisplays());
  m.selectDisplay(1);
  assert(std::get<std::string>(m.get("output.scale")) == "125%");
  assert(m.set(setting("output.scale"), std::string("150%")));
  assert(m.beginDisplayPreview());
  m.keepDisplays();
  assert(std::get<std::string>(m.get("output.scale")) == "150%");
  assert(!m.displayDirty());
  assert(m.set(setting("output.enabled"), false));
  m.selectDisplay(0);
  assert(!m.set(setting("output.enabled"), false));
  m.discardDisplayDraft();
  assert(std::get<bool>(m.get("output.enabled")));
  assert(!search("blur radius").empty());
  assert(search("zzzz nonexistent").empty());
  assert(!search("hover delay").empty());
}
