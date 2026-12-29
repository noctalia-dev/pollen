#include "catalog/catalog.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/bluetooth.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/network.h"
#include "pollen-desktop-ipc/recording.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>
#include <stdexcept>

namespace pollen {
  std::string Domain::title() const { return i18n::tr("settings.navigation.categories." + id + ".title"); }

  std::string Domain::summary() const { return i18n::tr("settings.navigation.categories." + id + ".summary"); }

  std::string Page::title() const { return i18n::tr("settings.navigation.sections." + id + ".title"); }

  std::string Page::summary() const { return i18n::tr("settings.navigation.sections." + id + ".summary"); }

  const std::vector<Domain>& domains() {
    static const std::vector<Domain> all{
        {"personal", "palette"},
        {"bars-panels", "layout-navbar"},
        {"desktop", "layout-dashboard"},
        {"workflow", "app-window"},
        {"input", "keyboard"},
        {"displays", "device-desktop"},
        {"sound", "volume"},
        {"connections", "access-point"},
        {"online-accounts", "cloud"},
        {"security", "shield-lock"},
        {"system", "adjustments-horizontal"},
        {"extensions", "puzzle"},
    };
    return all;
  }

  const std::vector<Page>& pages() {
    static const std::vector<Page> all{
        {"appearance", "personal", "palette"},
        {"wallpaper", "personal", "photo"},
        {"decorations", "personal", "app-window"},
        {"effects", "personal", "sparkles"},
        {"templates", "personal", "color-swatch", true},
        {.id = "bars",
         .domain = "bars-panels",
         .icon = "layout-navbar",
         .rebuildOnChange = true,
         .extra = PageExtra::BarManager},
        {"control-center", "bars-panels", "adjustments"},
        {.id = "panels", .domain = "bars-panels", .icon = "layout-sidebar", .extra = PageExtra::Panels},
        {"launcher", "bars-panels", "apps"},
        {"shared-appearance", "bars-panels", "palette"},
        {"screen-frame", "bars-panels", "frame"},
        {"notifications", "desktop", "bell"},
        {"desktop-icons", "desktop", "layout-grid"},
        {.id = "desktop-widgets", .domain = "desktop", .icon = "layout-dashboard", .extra = PageExtra::DesktopWidgets},
        {desktop::ipc::calendar::page, "desktop", "calendar-event"},
        {"screenshots", "desktop", "camera"},
        {desktop::ipc::recording::page, "desktop", "video"},
        {.id = "layout", .domain = "workflow", .icon = "layout-grid", .extra = PageExtra::LayoutPicker},
        {"overview", "workflow", "layout-dashboard"},
        {.id = "workspaces", .domain = "workflow", .icon = "layers-subtract", .extra = PageExtra::WorkspaceOutput},
        {"workspace-rules", "workflow", "layout-grid"},
        {"scratchpads", "workflow", "layers-subtract"},
        {.id = "rules", .domain = "workflow", .icon = "list-details", .view = PageView::Rules},
        {.id = "layers", .domain = "workflow", .icon = "layout-navbar", .view = PageView::Rules},
        {"keyboard", "input", "keyboard"},
        {"pointer", "input", "mouse"},
        {"touchpad", "input", "hand-move"},
        {.id = "keybinds", .domain = "input", .icon = "command", .view = PageView::Keybinds},
        {"gestures", "input", "hand-move"},
        {"tablet", "input", "device-tablet"},
        {"input-devices", "input", "adjustments-horizontal"},
        {.id = "displays",
         .domain = "displays",
         .icon = "device-desktop",
         .rebuildOnChange = true,
         .extra = PageExtra::DisplayMap},
        {"nightlight", "displays", "sun-moon"},
        {.id = "sound", .domain = "sound", .icon = "volume", .extra = PageExtra::Sound},
        {.id = desktop::ipc::network::page, .domain = "connections", .icon = "wifi", .extra = PageExtra::Network},
        {.id = desktop::ipc::bluetooth::page,
         .domain = "connections",
         .icon = "bluetooth",
         .extra = PageExtra::Bluetooth},
        {.id = "online-accounts", .domain = "online-accounts", .icon = "cloud", .extra = PageExtra::CalendarAccounts},
        {"power", "security", "battery-charging"},
        {.id = "login", .domain = "security", .icon = "lock", .extra = PageExtra::Login},
        {"privacy", "security", "shield-lock"},
        {.id = "profile", .domain = "system", .icon = "user-circle", .view = PageView::Profile},
        {"accessibility", "system", "accessible"},
        {.id = kRegionTimePage, .domain = "system", .icon = "clock", .extra = PageExtra::SystemClock},
        {"general", "system", "map-pin"},
        {.id = "apps", .domain = "system", .icon = "folder", .extra = PageExtra::DefaultApps},
        {"startup", "system", "power"},
        {"clipboard", "system", "clipboard"},
        {.id = "plugins", .domain = "extensions", .icon = "puzzle", .extra = PageExtra::Plugins},
        {"plugin-sources", "extensions", "git-branch"},
    };
    return all;
  }

  const Page* findPage(std::string_view id) {
    auto it = std::ranges::find(pages(), id, &Page::id);
    return it == pages().end() ? nullptr : &*it;
  }

  bool isProfilePage(std::string_view id) {
    const auto* found = findPage(id);
    return found && found->view == PageView::Profile;
  }

  const Page& page(std::string_view id) {
    auto it = std::ranges::find(pages(), id, &Page::id);
    if (it == pages().end()) {
      throw std::out_of_range("Unknown page");
    }
    return *it;
  }

  const Domain& domain(std::string_view id) {
    auto it = std::ranges::find(domains(), id, &Domain::id);
    if (it == domains().end()) {
      throw std::out_of_range("Unknown domain");
    }
    return *it;
  }

  const Setting& setting(std::string_view id) {
    for (const auto* catalog : {&settings(), &widgetSettings()}) {
      if (auto it = std::ranges::find(*catalog, id, &Setting::id); it != catalog->end()) {
        return *it;
      }
    }
    throw std::out_of_range("Unknown setting");
  }

  bool Page::inlineSection() const {
    // These sections get their rows from Desktop rather than catalog settings.
    if (extra == PageExtra::Network || extra == PageExtra::Plugins) {
      return true;
    }
    // Conditional rows may all disappear without changing the page's destination (model_test).
    return std::ranges::any_of(settings(), [this](const Setting& s) {
      return s.page == id && s.listed && s.essential && !s.surface();
    });
  }

  UmbrielFields Page::umbrielFields() const {
    bool compositor = view == PageView::Keybinds, other = false;
    for (const auto& field : settings()) {
      if (field.page == id) {
        if (field.usesUmbriel()) {
          compositor = true;
        } else {
          other = true;
        }
      }
    }
    return !compositor ? UmbrielFields::None : other ? UmbrielFields::Some : UmbrielFields::All;
  }

  std::vector<SearchHit> search(std::string_view query, const std::vector<Keybind>& keybinds, bool umbrielEditable) {
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
    if (terms.empty()) {
      return {};
    }

    struct Scored {
      int score;
      SearchHit hit;
    };

    std::vector<Scored> hits;
    auto score = [&](std::string_view title, std::string_view description) {
      const auto name = StringUtils::normalizeForSearch(title);
      const auto context = StringUtils::normalizeForSearch(description);
      int total = 0;
      for (const auto& term : terms) {
        if (name.contains(term)) {
          total += 5;
        } else if (context.contains(term)) {
          total += 1;
        } else {
          return 0;
        }
      }
      return total;
    };
    for (const auto& p : pages()) {
      auto context = p.summary() + " " + domain(p.domain).title();
      if (p.extra == PageExtra::Plugins) {
        context += " " + i18n::tr("settings.plugins.get");
      }
      if (p.extra == PageExtra::Login) {
        context +=
            " greeter wallpaper " + i18n::tr("settings.login.match") + " " + i18n::tr("settings.login.description");
      }
      if (p.id == "online-accounts") {
        context += " add calendar account accounts google icloud caldav ics ical subscription vdir local";
      }
      if (p.extra == PageExtra::SystemClock) {
        context += " timezone time zone system clock automatic synchronization NTP manual date daylight saving "
            + i18n::tr("settings.time.zone")
            + " "
            + i18n::tr("settings.time.automatic");
      }
      if (p.view == PageView::Profile) {
        context += " account profile avatar picture photo login username password administrator standard user "
            + i18n::tr("settings.users.password")
            + " "
            + i18n::tr("settings.users.role");
      }
      if (p.extra == PageExtra::Sound) {
        context += " audio speakers headphones microphone mic PipeWire EasyEffects presets "
            + i18n::tr("settings.sound.devices")
            + " "
            + i18n::tr("settings.sound.profiles")
            + " "
            + i18n::tr("settings.sound.input-port")
            + " "
            + i18n::tr("settings.sound.output-port")
            + " "
            + i18n::tr("settings.sound.system-sounds")
            + " "
            + i18n::tr("settings.sound.balance")
            + " "
            + i18n::tr("settings.sound.test-mic")
            + " "
            + i18n::tr("settings.sound.test-mono")
            + " "
            + i18n::tr("settings.sound.output")
            + " "
            + i18n::tr("settings.sound.input");
      }
      if (p.extra == PageExtra::Bluetooth) {
        context += " BlueZ Bluetooth preferred adapter rename trusted forget discoverable "
            + i18n::tr("settings.bluetooth.paired")
            + " "
            + i18n::tr("settings.bluetooth.visible");
      }
      if (p.extra == PageExtra::Network) {
        context += " NetworkManager Wi-Fi wifi Ethernet cellular IP IPv4 IPv6 gateway DNS autoconnect priority "
            + i18n::tr("settings.network.profiles");
      }
      if (p.extra == PageExtra::DefaultApps) {
        context += " " + i18n::tr("settings.apps.browse") + " " + i18n::tr("settings.apps.search");
      }
      const auto n = score(p.title(), context);
      if (n > 0) {
        hits.push_back({n + 1, {p.id, {}, {}}});
      }
    }
    for (const auto& s : settings()) {
      if (s.id == "control_center.home_right" || s.id == "plugins.enabled" || (!umbrielEditable && s.usesUmbriel())) {
        continue;
      }
      const auto& p = page(s.page);
      const auto n = score(
          s.title(),
          s.description()
              + " "
              + s.keywords
              + " "
              + i18n::tr("settings.navigation.groups." + s.group)
              + " "
              + p.title()
              + " "
              + s.id
      );
      if (n > 0) {
        hits.push_back({n, {s.page, s.id, {}}});
      }
    }
    if (umbrielEditable) {
      std::set<std::string> seenActions;
      for (const auto& b : keybinds) {
        const auto& action = b.action.empty() ? b.release : b.action;
        const auto n = score(
            keybindActionLabel(b), action + " " + b.trigger + " " + optionLabel(keybindGroup(b)) + " keyboard shortcut"
        );
        if (n > 0 && seenActions.insert(action).second) {
          hits.push_back({n, {"keybinds", "", action}});
        }
      }
    }
    std::ranges::stable_sort(hits, std::greater{}, &Scored::score);
    std::vector<SearchHit> result;
    result.reserve(hits.size());
    for (auto& h : hits) {
      result.push_back(std::move(h.hit));
    }
    return result;
  }

} // namespace pollen
