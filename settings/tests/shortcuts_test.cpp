#include "actions.h"
#include "core/application_identity.h"
#include "desktop_schema.h"
#include "features/keybinds/shortcut_groups.h"
#include "i18n/i18n.h"
#include "model/model.h"
#include "pollen-desktop-ipc/keybinds.h"
#include "test_check.h"

#include <algorithm>

using namespace pollen;

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadDesktopSchema();
  loadActions(umbrielActions());
  Model model;
  model.keybinds.load(
      {
          {.trigger = "Mod+0", .action = "workspace-switch --index 10"},
          {.trigger = "Mod+F9", .action = "window-close"},
          {.trigger = "Super+F9", .action = "overview-open"},
          {.trigger = "Mod+2", .action = "workspace-switch --index 2"},
          {.trigger = "Mod+F1", .release = "screenshot-region"},
      },
      {}, "Super"
  );
  const auto groups = shortcutGroups(model, "");
  TEST_CHECK(groups.size() == 4);
  TEST_CHECK(groups[0].id == "Overview" && groups[0].overlaps.at(2) == 1);
  TEST_CHECK(groups[1].id == "Screenshots" && groups[1].indices.front() == 4);
  TEST_CHECK(groups[2].id == "Windows" && groups[2].overlaps.at(1) == 2);
  TEST_CHECK(groups[3].id == "Workspaces" && groups[3].indices.size() == 2);
  TEST_CHECK(groups[3].indices[0] == 3 && groups[3].indices[1] == 0);
  TEST_CHECK(model.keybinds.items().front().trigger == "Mod+0");
  const auto filtered = shortcutGroups(model, "windows F9");
  TEST_CHECK(filtered.size() == 1 && filtered.front().overlaps.at(1) == 2);
  TEST_CHECK(shortcutGroups(model, "nonexistent").empty());
  const auto hits = search("screenshot-region", model.keybinds.items());
  TEST_CHECK(std::ranges::any_of(hits, [](const auto& hit) { return hit.keybindQuery == "screenshot-region"; }));

  const auto fields = desktopShortcuts(model, "");
  TEST_CHECK(fields.size() == desktop::ipc::keybinds::actions.size());
  TEST_CHECK(std::ranges::is_sorted(fields, {}, [](const Setting* field) { return field->title(); }));
  for (const auto& action : desktop::ipc::keybinds::actions) {
    TEST_CHECK(std::ranges::count(fields, &setting("keybinds." + std::string(action.key))) == 1);
  }
  const auto rename = desktopShortcuts(model, "desktop F2");
  TEST_CHECK(rename.size() == 1 && rename.front()->id == "keybinds.rename");
  const auto save = desktopShortcuts(model, "screenshot ctrl+s");
  TEST_CHECK(save.size() == 1 && save.front()->id == "keybinds.save");
  TEST_CHECK(desktopShortcuts(model, "nonexistent").empty());
}
