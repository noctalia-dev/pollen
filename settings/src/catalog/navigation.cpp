#include "catalog/catalog.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>
#include <stdexcept>

namespace pollen {
  // TODO: fake data. Hardcoded sample apps; read installed .desktop entries instead.
  const std::vector<MockApplication>& applications() {
    static const std::vector<MockApplication> all{
        {"firefox.desktop", "Firefox", "brand-firefox", "settings.apps.types.web-browser"},
        {"chromium.desktop", "Chromium", "brand-chrome", "settings.apps.types.web-browser"},
        {"org.gnome.Epiphany.desktop", "GNOME Web", "world", "settings.apps.types.web-browser"},
        {"thunderbird.desktop", "Thunderbird", "mail", "settings.apps.types.email-and-calendar"},
        {"org.gnome.Evolution.desktop", "Evolution", "mail", "settings.apps.types.email-and-calendar"},
        {"dev.noctalia.Luciole.desktop", "Luciole", "folder", "settings.apps.types.file-manager"},
        {"org.gnome.Nautilus.desktop", "Files", "folder", "settings.apps.types.file-manager"},
        {"thunar.desktop", "Thunar", "folder", "settings.apps.types.file-manager"},
        {"kitty.desktop", "Kitty", "terminal-2", "settings.apps.types.terminal-emulator"},
        {"foot.desktop", "Foot", "terminal-2", "settings.apps.types.terminal-emulator"},
        {"Alacritty.desktop", "Alacritty", "terminal-2", "settings.apps.types.terminal-emulator"},
        {"org.gnome.Console.desktop", "Console", "terminal-2", "settings.apps.types.terminal-emulator"},
        {"org.gnome.TextEditor.desktop", "Text Editor", "file-text", "settings.apps.types.text-editor"},
        {"org.kde.kate.desktop", "Kate", "file-code", "settings.apps.types.text-editor"},
        {"code.desktop", "Visual Studio Code", "brand-vscode", "settings.apps.types.code-editor"},
        {"org.gnome.Loupe.desktop", "Loupe", "photo", "settings.apps.types.image-viewer"},
        {"org.kde.gwenview.desktop", "Gwenview", "photo", "settings.apps.types.image-viewer"},
        {"org.gimp.GIMP.desktop", "GIMP", "photo-edit", "settings.apps.types.image-editor"},
        {"org.gnome.Evince.desktop", "Document Viewer", "file-type-pdf", "settings.apps.types.pdf-reader"},
        {"org.kde.okular.desktop", "Okular", "file-type-pdf", "settings.apps.types.document-viewer"},
        {"vlc.desktop", "VLC", "player-play", "settings.apps.types.media-player"},
        {"mpv.desktop", "mpv", "player-play", "settings.apps.types.media-player"},
    };
    return all;
  }

  const MockApplication& application(std::string_view id) {
    auto it = std::ranges::find(applications(), id, &MockApplication::id);
    if (it == applications().end()) {
      throw std::out_of_range("Unknown application");
    }
    return *it;
  }

  std::string Domain::title() const { return i18n::tr("settings.navigation.categories." + id + ".title"); }

  std::string Domain::summary() const { return i18n::tr("settings.navigation.categories." + id + ".summary"); }

  std::string Page::title() const { return i18n::tr("settings.navigation.sections." + id + ".title"); }

  std::string Page::summary() const { return i18n::tr("settings.navigation.sections." + id + ".summary"); }

  const std::vector<Domain>& domains() {
    static const std::vector<Domain> all{
        {"personal", "palette"},
        {"surfaces", "layout-dashboard"},
        {"workflow", "app-window"},
        {"input", "keyboard"},
        {"devices", "device-desktop"},
        {"connections", "access-point"},
        {"system", "adjustments-horizontal"},
        {"extensions", "puzzle"},
    };
    return all;
  }

  const std::vector<Page>& pages() {
    static const std::vector<Page> all{
        {.id = "profile",
         .domain = "personal",
         .icon = "user-circle",
         .related = {"login", "panels"},
         .view = PageView::Profile},
        {"appearance", "personal", "palette", {"templates", "wallpaper", "effects"}},
        {"templates", "personal", "color-swatch", {"appearance", "wallpaper"}, true},
        {"wallpaper", "personal", "photo", {"appearance", "bars"}},
        {"decorations", "personal", "app-window", {"appearance", "layout"}},
        {"effects", "personal", "sparkles", {"animations", "appearance", "accessibility"}},
        {.id = "animations",
         .domain = "personal",
         .icon = "sparkles",
         .related = {"effects", "accessibility"},
         .extra = PageExtra::GroupedToggles},
        {"login", "personal", "lock", {"power", "appearance"}},
        {.id = "bars",
         .domain = "surfaces",
         .icon = "layout-navbar",
         .related = {"dock", "launcher"},
         .rebuildOnChange = true,
         .extra = PageExtra::BarManager},
        {.id = "dock",
         .domain = "surfaces",
         .icon = "layout-bottombar",
         .related = {"bars", "launcher"},
         .rebuildOnChange = true,
         .extra = PageExtra::DockManager},
        {.id = "desktop-widgets",
         .domain = "surfaces",
         .icon = "layout-dashboard",
         .related = {"bars", "wallpaper"},
         .extra = PageExtra::DesktopWidgets},
        {"launcher", "surfaces", "apps", {"bars", "keybinds"}},
        {"panels", "surfaces", "layout-sidebar", {"bars", "notifications"}},
        {.id = "layout",
         .domain = "workflow",
         .icon = "layout-grid",
         .related = {"workspaces", "decorations", "rules"},
         .extra = PageExtra::LayoutPicker},
        {.id = "workspaces",
         .domain = "workflow",
         .icon = "layers-subtract",
         .related = {"workspace-rules", "overview", "gestures"},
         .extra = PageExtra::WorkspaceOutput},
        {"workspace-rules", "workflow", "layout-grid", {"workspaces", "layout"}},
        {"scratchpads", "workflow", "layers-subtract", {"rules", "keybinds"}},
        {"overview", "workflow", "layout-dashboard", {"workspaces", "launcher", "gestures"}},
        {.id = "rules",
         .domain = "workflow",
         .icon = "list-details",
         .related = {"layout", "privacy"},
         .view = PageView::Rules},
        {.id = "layers",
         .domain = "workflow",
         .icon = "layout-navbar",
         .related = {"rules", "panels"},
         .view = PageView::Rules},
        {"keyboard", "input", "keyboard", {"keybinds", "gestures"}},
        {"pointer", "input", "mouse", {"gestures", "layout"}},
        {"touchpad", "input", "hand-move", {"pointer", "gestures"}},
        {"tablet", "input", "device-tablet", {"pointer", "displays"}},
        {"input-devices", "input", "adjustments-horizontal", {"keyboard", "touchpad"}},
        {.id = "keybinds",
         .domain = "input",
         .icon = "command",
         .related = {"navigation-keys", "gestures"},
         .view = PageView::Keybinds},
        {"navigation-keys", "input", "arrow-autofit-width", {"keybinds", "keyboard"}},
        {"gestures", "input", "hand-move", {"keybinds", "workspaces"}},
        {.id = "displays",
         .domain = "devices",
         .icon = "device-desktop",
         .related = {"nightlight", "accessibility"},
         .rebuildOnChange = true,
         .extra = PageExtra::DisplayMap},
        {"nightlight", "devices", "sun-moon", {"displays", "appearance"}},
        {"sound", "devices", "volume", {"notifications", "bluetooth"}},
        {"network", "connections", "wifi", {"bluetooth", "privacy"}},
        {"bluetooth", "connections", "bluetooth", {"network", "sound"}},
        {"notifications", "system", "bell", {"sound", "privacy"}},
        {"startup", "system", "power", {"power", "apps"}},
        {"clipboard", "system", "clipboard", {"privacy", "keybinds"}},
        {"screenshots", "system", "camera", {"privacy", "keybinds"}},
        {"monitor", "system", "activity", {"bars", "notifications"}},
        {"power", "system", "battery-charging", {"login", "nightlight"}},
        {.id = "apps",
         .domain = "system",
         .icon = "folder",
         .related = {"launcher", "keybinds"},
         .extra = PageExtra::AppsHint},
        {"privacy", "system", "shield-lock", {"rules", "notifications"}},
        {"accessibility", "system", "accessible", {"appearance", "effects"}},
        {"general", "system", "settings", {"keyboard", "launcher"}},
        {"plugins", "extensions", "puzzle", {"plugin-sources", "bars", "desktop-widgets"}},
        {"plugin-sources", "extensions", "git-branch", {"plugins"}},
        // TODO: placeholder. The store lists nothing until pollen-desktop provides a plugin catalog.
        {"plugin-store", "extensions", "building-store", {"plugins", "plugin-sources"}},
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
      const auto n = score(p.title(), p.summary() + " " + domain(p.domain).title());
      if (n > 0) {
        hits.push_back({n + 1, {p.id, {}, {}}});
      }
    }
    for (const auto& s : settings()) {
      if (!umbrielEditable && s.usesUmbriel()) {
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
        const auto label = keybindActionLabel(b);
        const auto n = score(label, b.action + " " + b.trigger + " " + keybindGroup(b) + " keyboard shortcut");
        if (n > 0 && seenActions.insert(b.action).second) {
          hits.push_back({n, {"keybinds", "", b.action}});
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
