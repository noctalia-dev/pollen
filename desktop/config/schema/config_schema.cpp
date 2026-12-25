#include "config/schema/config_schema.h"

#include "config/schema/config_sections.h"
#include "config/schema/engine.h"

#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::config::schema {

  namespace {
    // Nested table mirroring path[from..] with a dummy leaf, so collectUnknownKeys
    // can report whether the deepest key is recognized.
    toml::table nestedFromPath(const std::vector<std::string>& path, std::size_t from) {
      toml::table root;
      toml::table* cur = &root;
      for (std::size_t i = from; i + 1 < path.size(); ++i) {
        cur->insert_or_assign(path[i], toml::table{});
        cur = cur->get(path[i])->as_table();
      }
      cur->insert_or_assign(path.back(), 0); // dummy leaf
      return root;
    }

  } // namespace

  bool isKnownConfigPath(const std::vector<std::string>& path) {
    if (path.empty()) {
      return false;
    }
    const std::string& section = path[0];

    // Bar lives at the config root (named bars + monitor overrides), not a section
    // schema. {"bar"} / {"bar",name} / {"bar",name,"monitor"[,match]} are container
    // levels; deeper keys validate against the bar field schemas.
    if (section == "bar") {
      if (path.size() <= 2) {
        return true;
      }
      if (path[2] == "monitor") {
        if (path.size() <= 4) {
          return true;
        }
        std::vector<std::string> unknown;
        collectUnknownKeys(nestedFromPath(path, 4), barMonitorOverrideSchema(), "bar", unknown);
        return unknown.empty();
      }
      if (path.size() == 3 && (path[2] == "position" || path[2] == "name")) {
        return true; // emitted/keyed outside barFieldsSchema
      }
      std::vector<std::string> unknown;
      collectUnknownKeys(nestedFromPath(path, 2), barFieldsSchema(), "bar", unknown);
      return unknown.empty();
    }

    if (section == "desktop_widgets" && path.size() >= 3) {
      if (path[1] == "profile") {
        if (!validDesktopWidgetName(path[2])
            || (path.size() >= 5 && path[3] != "canvas" && (path[3] != "widget" || !validDesktopWidgetName(path[4])))
            || (path.size() > 6 && (path[3] != "widget" || path[5] != "settings"))) {
          return false;
        }
      } else if (path[1] != "grid" || path.size() > 3) {
        return false;
      }
    }

    // [plugin_settings."author/plugin"].<key>, open schema; keys validate against
    // the manifest in config_validate's validatePluginSettings, not here.
    if (section == "plugin_settings") {
      return path.size() <= 3;
    }

    if (path.size() < 2) {
      return false; // a bare section is not a setting path
    }
    const auto* spec = findSection(section);
    if (!spec) {
      return false;
    }
    std::vector<std::string> unknown;
    spec->collectUnknown(nestedFromPath(path, 1), unknown);
    return unknown.empty();
  }

} // namespace pollen::desktop::config::schema
