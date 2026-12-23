#include "features/apps/startup.h"

#include "icons/desktop_entry.h"
#include "util/string_utils.h"

#include <algorithm>
#include <glib.h>

namespace pollen::startup {
  bool Command::valid() const { return !StringUtils::isBlank(text) && !text.contains('\0'); }

  Picker::Picker(const StringList& exclude) {
    checkDesktopEntryReload();
    for (const auto& entry : desktopEntries()) {
      if ((entry.exec.empty() && !entry.dbusActivatable)
          || !entry.path.starts_with('/')
          || !g_utf8_validate(entry.path.c_str(), -1, nullptr)) {
        continue;
      }
      // Umbriel runs shell commands. Let GIO interpret Exec field codes and launch options (associations_test).
      auto command = "gio launch " + StringUtils::shellQuote(entry.path);
      if (!std::ranges::contains(exclude, command)) {
        choices.push_back({{entry.id + ".desktop", entry.name, entry.icon}, std::move(command)});
      }
    }
  }

  std::vector<const Choice*> Picker::matches(std::string_view query) const {
    const auto key = StringUtils::normalizeForSearch(StringUtils::trimView(query));
    std::vector<const Choice*> matches;
    for (const auto& choice : choices) {
      if (key.empty()
          || StringUtils::normalizeForSearch(choice.app.name).contains(key)
          || StringUtils::normalizeForSearch(choice.app.id).contains(key)) {
        matches.push_back(&choice);
      }
    }
    return matches;
  }

  const apps::Application* Picker::application(std::string_view command) const {
    // Match the whole command so a shell suffix always stays visible and editable (associations_test).
    const auto match = std::ranges::find(choices, command, &Choice::command);
    return match == choices.end() ? nullptr : &match->app;
  }
} // namespace pollen::startup
