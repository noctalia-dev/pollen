#include "catalog.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>
#include <stdexcept>

namespace pollen {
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
        {"personal", "palette"}, {"surfaces", "layout-dashboard"}, {"workflow", "app-window"},
        {"input", "keyboard"},   {"devices", "device-desktop"},    {"system", "adjustments-horizontal"},
    };
    return all;
  }

  const std::vector<Page>& pages() {
    static const std::vector<Page> all{
        {"profile", "personal", "user-circle", {"login", "control-center"}},
        {"appearance", "personal", "palette", {"wallpaper", "effects"}},
        {"wallpaper", "personal", "photo", {"appearance", "panels"}},
        {"panels", "surfaces", "layout-navbar", {"dock", "desktop"}},
        {"dock", "surfaces", "layout-bottombar", {"panels", "desktop"}},
        {"desktop-widgets", "surfaces", "layout-dashboard", {"panels", "wallpaper"}},
        {"floating-panels", "surfaces", "layout-sidebar", {"panels", "appearance"}},
        {"control-center", "surfaces", "adjustments-horizontal", {"floating-panels", "notifications"}},
        {"desktop", "surfaces", "apps", {"panels", "shortcuts"}},
        {"notifications", "surfaces", "bell", {"sound", "privacy"}},
        {"login", "personal", "lock", {"power", "appearance"}},
        {"decorations", "personal", "app-window", {"appearance", "layout"}},
        {"plugins", "surfaces", "puzzle", {"panels", "desktop-widgets"}},
        {"layout", "workflow", "layout-grid", {"workspaces", "decorations", "rules"}},
        {"workspaces", "workflow", "layers-subtract", {"workspace-rules", "overview", "gestures"}},
        {"workspace-rules", "workflow", "layout-grid", {"workspaces", "layout"}},
        {"scratchpads", "workflow", "layers-subtract", {"rules", "shortcuts"}},
        {"overview", "workflow", "layout-dashboard", {"workspaces", "gestures"}},
        {"rules", "workflow", "list-details", {"layout", "privacy"}},
        {"layers", "workflow", "layout-navbar", {"rules", "floating-panels"}},
        {"effects", "workflow", "sparkles", {"animations", "appearance", "accessibility"}},
        {"animations", "workflow", "sparkles", {"effects", "accessibility"}},
        {"keyboard", "input", "keyboard", {"shortcuts", "gestures"}},
        {"pointer", "input", "mouse", {"gestures", "layout"}},
        {"touchpad", "input", "hand-move", {"pointer", "gestures"}},
        {"tablet", "input", "device-tablet", {"pointer", "displays"}},
        {"devices", "input", "adjustments-horizontal", {"keyboard", "touchpad"}},
        {"shortcuts", "input", "command", {"navigation-keys", "gestures"}},
        {"navigation-keys", "input", "arrow-autofit-width", {"shortcuts", "keyboard"}},
        {"gestures", "input", "hand-move", {"shortcuts", "workspaces"}},
        {"displays", "devices", "device-desktop", {"nightlight", "accessibility"}},
        {"nightlight", "devices", "sun-moon", {"displays", "appearance"}},
        {"sound", "devices", "volume", {"notifications", "connections"}},
        {"connections", "devices", "wifi", {"sound", "privacy"}},
        {"startup", "system", "power", {"power", "apps"}},
        {"clipboard", "system", "clipboard", {"privacy", "shortcuts"}},
        {"screenshots", "system", "camera", {"privacy", "shortcuts"}},
        {"monitor", "system", "activity", {"panels", "notifications"}},
        {"power", "system", "battery-charging", {"login", "nightlight"}},
        {"apps", "system", "folder", {"desktop", "shortcuts"}},
        {"privacy", "system", "shield-lock", {"rules", "notifications"}},
        {"accessibility", "system", "accessible", {"appearance", "effects"}},
        {"general", "system", "settings", {"keyboard", "desktop"}},
    };
    return all;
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
    const auto& catalog = id.starts_with("widget.") ? widgetSettings() : settings();
    auto it = std::ranges::find(catalog, id, &Setting::id);
    if (it == catalog.end()) {
      throw std::out_of_range("Unknown setting");
    }
    return *it;
  }

  std::vector<SearchHit> search(std::string_view query) {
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
    std::set<std::string> seenActions;
    for (const auto& b : defaultBindings()) {
      const auto label = bindingLabel(b);
      const auto n = score(label, b.action + " " + b.trigger + " " + bindingGroup(b) + " keyboard shortcut");
      if (n > 0 && seenActions.insert(b.action).second) {
        hits.push_back({n, {"shortcuts", "", b.action}});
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

  Model::Model(Profile profile) {
    m_bars.push_back(defaultSurface(false, "default"));
    m_widgetTypes = {{"cpu", "sysmon"},           {"date", "clock"},        {"input_volume", "volume"},
                     {"output_volume", "volume"}, {"network_rx", "sysmon"}, {"network_tx", "sysmon"},
                     {"ram", "sysmon"},           {"temp", "sysmon"}};
    m_widgetValues["date"]["widget.clock.format"] = std::string("{:%a %d %b}");
    m_widgetValues["input_volume"]["widget.volume.device"] = std::string("Input");
    m_widgetValues["output_volume"]["widget.volume.device"] = std::string("Output");
    m_dock = defaultSurface(true, "dock");
    for (const auto& s : settings()) {
      if (s.binding || collections.contains(s.page) || s.page == "panels" || s.page == "dock") {
        continue;
      }
      if (s.page == "workspaces" && s.id.starts_with("output.")) {
        for (auto& out : m_workspaceOutputs) {
          out.emplace(s.id, s.initial);
        }
        continue;
      }
      if (s.page == "displays") {
        for (auto& out : m_draft.outputs) {
          out.emplace(s.id, s.initial);
        }
      } else {
        m_values.emplace(s.id, s.initial);
      }
    }
    m_draft.outputs[1]["output.mode"] = std::string("1920 × 1080");
    m_draft.outputs[1]["output.refresh"] = std::string("60 Hz");
    m_draft.outputs[1]["output.scale"] = std::string("125%");
    m_confirmed = m_draft;
    m_initialProfile["profile.display_name"] = std::move(profile.displayName);
    m_initialProfile["profile.portrait"] = std::string(profile.picture.empty() ? "Initials" : "Photo");
    m_initialProfile["shell.avatar_path"] = std::move(profile.picture);
    resetPage("profile");
  }

  const Value& Model::get(const Setting& s) const {
    if (s.binding) {
      return registry.find(s.id)->displayed;
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      const auto& group = it->second;
      if (group.entries.empty()) {
        return s.initial;
      }
      const auto& fields = group.entries.at(group.selected);
      auto value = fields.find(s.id);
      return value == fields.end() ? s.initial : value->second;
    }
    if (s.page == "workspaces" && s.id.starts_with("output.")) {
      return m_workspaceOutputs[m_workspaceOutput].at(s.id);
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return s.initial;
      }
      const auto& values = desktopWidgets[m_selectedDesktopWidget].settings;
      auto it = values.find(s.id);
      return it == values.end() ? s.initial : it->second;
    }
    if (s.page == "widget") {
      auto it = m_widgetValues.find(m_selectedWidget);
      if (it != m_widgetValues.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return s.initial;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      const auto& profile = surfaceProfile(dock);
      auto it = profile.overrides.find(monitorScope(dock));
      if (it != profile.overrides.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return profile.base.at(s.id);
    }
    return s.page == "displays" ? m_draft.outputs[m_display].at(s.id) : m_values.at(s.id);
  }
  const Value& Model::get(std::string_view id) const { return get(setting(id)); }

  bool Model::set(const Setting& s, Value value) {
    if (s.binding) {
      return registry.set(s.id, value);
    }
    if (value.index() != s.initial.index()) {
      return false;
    }
    if ((s.control == Control::Choice || s.control == Control::Segmented || s.control == Control::Application)
        && !std::ranges::contains(s.choices, std::get<std::string>(value))) {
      return false;
    }
    if (s.control == Control::OptionalStepper) {
      auto n = std::get<std::optional<int>>(value);
      if (n && (*n < s.minimum || *n > s.maximum)) {
        return false;
      }
    }
    if (std::holds_alternative<StringList>(value) && !s.choices.empty()) {
      std::set<std::string> seen;
      for (const auto& item : std::get<StringList>(value)) {
        if (!std::ranges::contains(s.choices, item) || !seen.insert(item).second) {
          return false;
        }
      }
    }
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const int n = std::get<int>(value);
      if (n < s.minimum || n > s.maximum) {
        return false;
      }
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      auto& group = it->second;
      if (group.entries.empty()) {
        return false;
      }
      auto& fields = group.entries.at(group.selected);
      if (value == s.initial) {
        fields.erase(s.id);
      } else {
        fields[s.id] = std::move(value);
      }
      return true;
    }
    if (s.page == "workspaces" && s.id.starts_with("output.")) {
      m_workspaceOutputs[m_workspaceOutput][s.id] = std::move(value);
      return true;
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return false;
      }
      desktopWidgets[m_selectedDesktopWidget].settings[s.id] = std::move(value);
      return true;
    }
    if (s.page == "widget") {
      if (m_selectedWidget.empty()) {
        return false;
      }
      m_widgetValues[m_selectedWidget][s.id] = std::move(value);
      return true;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base[s.id] = std::move(value);
      } else {
        profile.overrides.at(scope)[s.id] = std::move(value);
      }
      return true;
    }
    if (s.page == "displays") {
      if (displayPreviewing()) {
        return false;
      }
      if (s.id == "output.enabled"
          && !std::get<bool>(value)
          && !std::get<bool>(m_draft.outputs[1 - m_display].at(s.id))) {
        return false;
      }
      if (s.id == "output.focus_at_startup" && std::get<bool>(value)) {
        m_draft.outputs[1 - m_display][s.id] = false;
      }
      m_draft.outputs[m_display][s.id] = std::move(value);
    } else {
      m_values[s.id] = std::move(value);
      if (s.id == "accessibility.reduce_motion") {
        const bool enabled = !std::get<bool>(m_values.at(s.id));
        m_values["shell.animation.enabled"] = enabled;
        m_values["animation.enabled"] = enabled;
      }
      if (s.id == "shell.animation.enabled" || s.id == "animation.enabled") {
        m_values["accessibility.reduce_motion"] = !std::get<bool>(m_values.at("shell.animation.enabled"))
            && !std::get<bool>(m_values.at("animation.enabled"));
      }
    }
    return true;
  }

  bool Model::changed(const Setting& s) const {
    if (s.binding) {
      return registry.find(s.id)->overrideValue.has_value();
    }
    if (auto initial = m_initialProfile.find(s.id); initial != m_initialProfile.end()) {
      return get(s) != initial->second;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      return monitorScope(dock).empty() ? get(s) != s.initial : !inherited(s);
    }
    return s.page == "displays" ? get(s) != m_confirmed.outputs[m_display].at(s.id) : get(s) != s.initial;
  }
  bool Model::resetPage(std::string_view id) {
    if (auto group = collections.find(id); group != collections.end()) {
      group->second = defaultCollections().at(group->first);
      return true;
    }
    if (id == "displays") {
      discardDisplayDraft();
      return true;
    }
    if (id == "panels" || id == "dock") {
      const bool dock = id == "dock";
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base = defaultSurface(dock, profile.name).base;
      } else {
        profile.overrides.at(scope).clear();
      }
      return true;
    }
    if (id == "desktop-widgets") {
      desktopWidgets.clear();
    }
    if (id == "shortcuts") {
      bindings.reset();
    }
    for (const auto& s : settings()) {
      if (s.page == id) {
        if (s.binding) {
          registry.reset(s.id);
          continue;
        }
        auto initial = m_initialProfile.find(s.id);
        set(s, initial != m_initialProfile.end() ? initial->second : s.initial);
      }
    }
    return true;
  }
  std::size_t Model::changedCount(std::string_view id) const {
    std::size_t count = 0;
    for (const auto& s : settings()) {
      if (!collections.contains(s.page) && s.page != "displays" && (id.empty() || s.page == id) && changed(s)) {
        ++count;
      }
    }
    for (const auto& [key, group] : collections) {
      if ((id.empty() || id == key) && group.entries != defaultCollections().at(key).entries) {
        ++count;
      }
    }
    if ((id.empty() || id == "displays") && displayDirty()) {
      ++count;
    }
    if ((id.empty() || id == "shortcuts") && bindings.changed()) {
      ++count;
    }
    if ((id.empty() || id == "desktop-widgets") && !desktopWidgets.empty()) {
      ++count;
    }
    return count;
  }
  void Model::addDesktopWidget(std::string type) {
    std::string id = type;
    for (int n = 2; std::ranges::any_of(desktopWidgets, [&](const auto& w) { return w.id == id; }); ++n) {
      id = type + "_" + std::to_string(n);
    }
    DesktopWidget widget;
    widget.id = std::move(id);
    widget.type = std::move(type);
    widget.x = 320 + static_cast<int>(desktopWidgets.size() % 4) * 200;
    widget.y = 200 + static_cast<int>(desktopWidgets.size() / 4) * 180;
    desktopWidgets.push_back(std::move(widget));
  }
  bool Model::moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion) {
    auto valid = [](std::string_view id) { return id == "bar.start" || id == "bar.center" || id == "bar.end"; };
    if (!valid(source) || !valid(target)) {
      return false;
    }
    auto from = std::get<StringList>(get(source));
    if (index >= from.size()) {
      return false;
    }
    auto into = source == target ? from : std::get<StringList>(get(target));
    if (insertion > into.size()) {
      return false;
    }
    if (source == target) {
      if (insertion == index || insertion == index + 1) {
        return false;
      }
      auto item = std::move(from[index]);
      from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
      if (insertion > index) {
        --insertion;
      }
      from.insert(from.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
      return set(setting(source), std::move(from));
    }
    if (std::ranges::contains(into, from[index])) {
      return false;
    }
    auto item = std::move(from[index]);
    from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
    into.insert(into.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
    set(setting(source), std::move(from));
    set(setting(target), std::move(into));
    return true;
  }

  std::string Model::widgetType(std::string_view name) const {
    auto it = m_widgetTypes.find(name);
    return it != m_widgetTypes.end() ? it->second : std::string(name);
  }
  std::string Model::addWidget(std::string type) {
    std::string name = type;
    auto used = [&](std::string_view candidate) {
      if (m_widgetTypes.contains(candidate)) {
        return true;
      }
      for (const auto& bar : m_bars) {
        for (const auto& key : {"bar.start", "bar.center", "bar.end"}) {
          if (std::ranges::contains(std::get<StringList>(bar.base.at(key)), candidate)) {
            return true;
          }
          for (const auto& [_, scope] : bar.overrides) {
            if (scope.contains(key) && std::ranges::contains(std::get<StringList>(scope.at(key)), candidate)) {
              return true;
            }
          }
        }
      }
      return false;
    };
    for (int i = 2; used(name); ++i) {
      name = type + "_" + std::to_string(i);
    }
    m_widgetTypes[name] = std::move(type);
    return name;
  }
  void Model::resetWidget() { m_widgetValues.erase(m_selectedWidget); }

  SurfaceProfile Model::defaultSurface(bool dock, std::string name) {
    SurfaceProfile p{.name = std::move(name), .base = {}, .overrides = {}};
    for (const auto& s : settings()) {
      if (s.page == (dock ? "dock" : "panels")) {
        p.base.emplace(s.id, s.initial);
      }
    }
    return p;
  }
  SurfaceProfile& Model::mutableSurfaceProfile(bool dock) { return dock ? m_dock : m_bars.at(m_bar); }
  const SurfaceProfile& Model::surfaceProfile(bool dock) const { return dock ? m_dock : m_bars.at(m_bar); }
  std::string Model::monitorScope(bool dock) const { return dock ? m_dockScope : m_barScope; }
  void Model::selectMonitorScope(bool dock, std::string scope) {
    if (scope.empty() || surfaceProfile(dock).overrides.contains(scope)) {
      (dock ? m_dockScope : m_barScope) = std::move(scope);
    }
  }
  bool Model::addMonitorOverride(bool dock, std::string monitor) {
    if (monitor.empty()) {
      return false;
    }
    auto& overrides = mutableSurfaceProfile(dock).overrides;
    if (!overrides.try_emplace(monitor).second) {
      return false;
    }
    selectMonitorScope(dock, std::move(monitor));
    return true;
  }
  void Model::removeMonitorOverride(bool dock) {
    mutableSurfaceProfile(dock).overrides.erase(monitorScope(dock));
    selectMonitorScope(dock, {});
  }
  bool Model::inherited(const Setting& s) const {
    bool dock = s.page == "dock";
    if (s.page != "panels" && !dock) {
      return false;
    }
    const auto scope = monitorScope(dock);
    return !scope.empty() && !surfaceProfile(dock).overrides.at(scope).contains(s.id);
  }
  void Model::resetInherited(const Setting& s) {
    const bool dock = s.page == "dock";
    const auto scope = monitorScope(dock);
    if (!scope.empty()) {
      mutableSurfaceProfile(dock).overrides.at(scope).erase(s.id);
    }
  }
  void Model::selectBar(std::size_t index) {
    if (index < m_bars.size()) {
      m_bar = index;
      m_barScope.clear();
    }
  }
  namespace {
    bool validBarName(std::string_view n) {
      return !n.empty()
          && std::ranges::all_of(n, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
    }
  } // namespace
  bool Model::addBar(std::string name) {
    if (!validBarName(name) || std::ranges::any_of(m_bars, [&](const auto& b) { return b.name == name; })) {
      return false;
    }
    m_bars.push_back(defaultSurface(false, std::move(name)));
    selectBar(m_bars.size() - 1);
    return true;
  }
  bool Model::renameBar(std::string name) {
    if (!validBarName(name)
        || std::ranges::any_of(m_bars, [&](const auto& b) { return &b != &m_bars[m_bar] && b.name == name; })) {
      return false;
    }
    m_bars[m_bar].name = std::move(name);
    return true;
  }
  bool Model::deleteBar() {
    if (m_bars.size() == 1) {
      return false;
    }
    m_bars.erase(m_bars.begin() + static_cast<std::ptrdiff_t>(m_bar));
    selectBar(std::min(m_bar, m_bars.size() - 1));
    return true;
  }
  bool Model::moveBar(int offset) {
    auto target = static_cast<std::ptrdiff_t>(m_bar) + offset;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(m_bars.size())) {
      return false;
    }
    std::swap(m_bars[m_bar], m_bars[static_cast<std::size_t>(target)]);
    m_bar = static_cast<std::size_t>(target);
    return true;
  }

  void Model::selectDisplay(std::size_t index) {
    if (index < 2) {
      m_display = index;
    }
  }
  bool Model::displayDirty() const { return m_draft != m_confirmed; }
  bool Model::beginDisplayPreview() {
    if (!displayDirty() || displayPreviewing()) {
      return false;
    }
    m_displayBefore = m_confirmed;
    m_confirmed = m_draft;
    return true;
  }
  void Model::keepDisplays() { m_displayBefore.reset(); }
  void Model::revertDisplays() {
    if (m_displayBefore) {
      m_confirmed = *m_displayBefore;
      m_displayBefore.reset();
    }
    m_draft = m_confirmed;
    m_reversed = m_draft.reversed;
  }
  void Model::discardDisplayDraft() { revertDisplays(); }
  bool Model::swapDisplays() {
    if (displayPreviewing()) {
      return false;
    }
    m_draft.reversed = !m_draft.reversed;
    m_reversed = m_draft.reversed;
    return true;
  }
} // namespace pollen
