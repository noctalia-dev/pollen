#include "shortcuts/bindings.h"

#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>

namespace pollen {
  namespace {
#include "generated/bindings_data.inc"

    std::string human(std::string_view raw) {
      std::string value(raw);
      std::ranges::replace(value, '-', ' ');
      if (!value.empty()) {
        value[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(value[0])));
      }
      return value;
    }
    bool validSubmapName(std::string_view name) {
      return !StringUtils::trimView(name).empty() && name != "reset" && name != "disable" && !name.contains(']');
    }

    bool actionValid(std::string_view action) {
      if (action.empty()) {
        return true;
      }
      auto name = actionName(action);
      const auto* spec = findAction(name);
      if (!spec) {
        return false;
      }
      // Validate the action without running the command.
      const auto args = StringUtils::trimView(action.substr(name.size()));
      if (name == "submap") {
        return args == "reset" || validSubmapName(args);
      }
      if (spec->arguments.starts_with('<') && args.empty()) {
        return false;
      }
      return true;
    }
  } // namespace

  const std::vector<ActionInfo>& actions() { return kActions; }
  const ActionInfo* findAction(std::string_view name) {
    const auto it = std::ranges::find(kActions, name, &ActionInfo::name);
    return it == kActions.end() ? nullptr : &*it;
  }
  std::vector<const ActionInfo*> matchingActions(std::string_view query, std::string_view group) {
    const auto normalized = StringUtils::normalizeForSearch(query);
    const auto terms = StringUtils::splitWhitespace(normalized);
    std::vector<const ActionInfo*> matches;
    for (const auto& action : actions()) {
      if (group != "All" && group != action.group) {
        continue;
      }
      const auto searchable = StringUtils::normalizeForSearch(
          action.name + " " + actionLabel(action.name) + " " + action.description + " " + action.group
      );
      if (std::ranges::all_of(terms, [&](const auto& term) { return searchable.contains(term); })) {
        matches.push_back(&action);
      }
    }
    // Enter chooses the first result. An exact command should beat a longer name containing it.
    std::ranges::stable_partition(matches, [&](const auto* action) { return action->name == normalized; });
    return matches;
  }
  std::string actionName(std::string_view action) { return std::string(action.substr(0, action.find(' '))); }
  std::string actionLabel(std::string_view action) {
    const auto name = actionName(action);
    const auto label = i18n::Service::instance().lookup("settings.bindings.actions." + name);
    if (!label.empty() && action == name) {
      return std::string(label);
    }
    if (action == "spawn noctalia msg panel-toggle launcher") {
      return i18n::tr("settings.bindings.launcher");
    }
    if (action == "spawn kitty") {
      return i18n::tr("settings.bindings.terminal");
    }
    if (action.starts_with("spawn noctalia msg volume-")) {
      return human(action.substr(19));
    }
    if (action.starts_with("spawn noctalia msg brightness-")) {
      return human(action.substr(19));
    }
    if (action.starts_with("spawn noctalia msg media ")) {
      return i18n::tr("settings.bindings.media", "action", action.substr(25));
    }
    if (action.starts_with("workspace-switch --index ")) {
      return i18n::tr("settings.bindings.workspace", "index", action.substr(25));
    }
    if (action.starts_with("window-move-to-workspace --index ")) {
      return i18n::tr(
          "settings.bindings.move", "index", action.substr(std::string_view("window-move-to-workspace --index ").size())
      );
    }
    if (action.starts_with("spawn ")) {
      return i18n::tr("settings.bindings.launch", "name", action.substr(6));
    }
    if (action.starts_with("submap ")) {
      const auto target = StringUtils::trimView(action.substr(7));
      return target == "reset" ? i18n::tr("settings.bindings.previous-submap")
                               : i18n::tr("settings.bindings.switch-named", "name", target);
    }
    if (const auto* info = findAction(name)) {
      return info->description;
    }
    return human(name);
  }

  std::string shortcutLabel(std::string_view trigger) { return StringUtils::replaceAll(trigger, "+", " + "); }
  std::string bindingLabel(const Binding& b) { return actionLabel(b.action.empty() ? b.release : b.action); }
  std::string bindingGroup(const Binding& b) {
    if (b.action.starts_with("spawn noctalia msg volume-")
        || b.action.starts_with("spawn noctalia msg media ")
        || b.action.starts_with("spawn noctalia msg brightness-")) {
      return "Media & brightness";
    }
    const auto* info = findAction(actionName(b.action.empty() ? b.release : b.action));
    return info ? info->group : "System";
  }
  std::optional<std::string> canonicalTrigger(std::string_view trigger, std::string_view modKey) {
    auto raw = StringUtils::toLower(trigger);
    std::erase_if(raw, [](unsigned char c) { return std::isspace(c) != 0; });
    const auto tokens = StringUtils::split(raw, '+');
    if (std::ranges::any_of(tokens, &std::string_view::empty)) {
      return {};
    }
    auto modifier = [modKey](std::string_view s) -> std::optional<std::string> {
      if (s == "mod") {
        return modKey == "Alt" || modKey == "Shift" || modKey == "Ctrl" ? StringUtils::toLower(modKey) : "super";
      }
      if (s == "logo" || s == "win" || s == "super") {
        return "super";
      }
      if (s == "control" || s == "ctrl") {
        return "ctrl";
      }
      if (s == "alt" || s == "shift") {
        return std::string(s);
      }
      return {};
    };
    std::vector<std::string> mods;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
      auto m = modifier(tokens[i]);
      if (!m || std::ranges::contains(mods, *m)) {
        return {};
      }
      mods.push_back(*m);
    }
    auto last = tokens.back();
    if (auto m = modifier(last)) {
      if (std::ranges::contains(mods, *m)) {
        return {};
      }
      mods.push_back(*m);
      std::ranges::sort(mods);
      return "tap:" + StringUtils::join(mods, "+") + "+";
    }
    if (last.starts_with("wheel") || last.starts_with("mouse")) {
      static const std::vector<std::string> special{"wheelup",     "wheeldown", "wheelleft",
                                                    "wheelright",  "mouseleft", "mouseright",
                                                    "mousemiddle", "mouseback", "mouseforward"};
      if (mods.empty() || !std::ranges::contains(special, last)) {
        return {};
      }
      std::ranges::sort(mods);
      return StringUtils::join(mods, "+") + "+" + std::string(last);
    }
    mods.emplace_back(last);
    auto chord = parseKeyChordSpec(StringUtils::join(mods, "+"), true);
    if (!chord) {
      return {};
    }
    return StringUtils::toLower(keyChordToString(*chord));
  }
  bool bindingMatches(const Binding& b, std::string_view query) {
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
    const std::string searchable = StringUtils::normalizeForSearch(
        bindingLabel(b)
        + " "
        + b.trigger
        + " "
        + b.action
        + " "
        + b.release
        + " "
        + b.context
        + " "
        + b.nextSubmap
        + " "
        + bindingGroup(b)
    );
    return std::ranges::all_of(terms, [&](const auto& term) { return searchable.contains(term); });
  }
  std::vector<std::string> BindingStore::submaps(const Binding& draft) const {
    std::vector<std::string> names;
    const auto add = [&](std::string_view name) {
      if (validSubmapName(name) && !std::ranges::contains(names, name)) {
        names.emplace_back(name);
      }
    };
    const auto collect = [&](const Binding& b) {
      add(b.context);
      add(b.nextSubmap);
      for (std::string_view command : {std::string_view(b.action), std::string_view(b.release)}) {
        if (command.starts_with("submap ")) {
          add(StringUtils::trimView(command.substr(7)));
        }
      }
    };
    for (const auto& binding : m_items) {
      collect(binding);
    }
    collect(draft);
    std::ranges::sort(names);
    return names;
  }
  std::optional<std::string>
  BindingStore::conflict(std::string_view keys, std::string_view context, std::optional<std::size_t> editing) const {
    const auto trigger = canonicalTrigger(keys, m_modKey);
    if (!trigger) {
      return {};
    }
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      if ((!editing || i != *editing)
          && m_items[i].context == context
          && canonicalTrigger(m_items[i].trigger, m_modKey) == trigger) {
        return i18n::tr(
            isDefault(i) ? "settings.bindings.conflict-inherited" : "settings.bindings.conflict", "keys",
            shortcutLabel(keys)
        );
      }
    }
    return {};
  }
  std::optional<std::string> BindingStore::validate(const Binding& b, std::optional<std::size_t> editing) const {
    const auto trigger = canonicalTrigger(b.trigger, m_modKey);
    if (!trigger) {
      return i18n::tr("settings.bindings.invalid-trigger");
    }
    if (auto issue = conflict(b.trigger, b.context, editing)) {
      return issue;
    }
    if (!b.release.empty()
        && (trigger->starts_with("tap:")
            || trigger->contains("+wheel")
            || actionName(b.release) == "layout-scroll-drag")) {
      return i18n::tr("settings.bindings.invalid-release");
    }
    if (b.action.empty() && b.release.empty()) {
      return i18n::tr("settings.bindings.missing-action");
    }
    if (!actionValid(b.action) || !actionValid(b.release)) {
      return i18n::tr("settings.bindings.invalid-action");
    }
    if ((!b.context.empty() && !validSubmapName(b.context))
        || (!b.nextSubmap.empty() && b.nextSubmap != "reset" && !validSubmapName(b.nextSubmap))) {
      return i18n::tr("settings.bindings.invalid-submap");
    }
    if (b.cooldownMs < 0 || b.cooldownMs > 3600000) {
      return i18n::tr("settings.bindings.invalid-cooldown");
    }
    if (editing) {
      if (*editing >= m_items.size()) {
        return i18n::tr("settings.bindings.missing-binding");
      }
      const auto& original = m_items[*editing];
      if (const auto* base = defaultFor(*editing)) {
        if (b.trigger != original.trigger || b.context != original.context) {
          return i18n::tr("settings.bindings.default-trigger");
        }
        if (base->requiresPress && b.action.empty()) {
          return i18n::tr("settings.bindings.default-press");
        }
      }
    }
    return {};
  }
  bool BindingStore::save(Binding b, std::optional<std::size_t> editing) {
    if (validate(b, editing)) {
      return false;
    }
    if (editing && std::ranges::contains(m_defaults, b, &DefaultBinding::binding)) {
      remove(*editing);
      return true;
    }
    if (editing && !isDefault(*editing)) {
      m_items[*editing] = std::move(b);
    } else {
      m_items.insert(m_items.begin() + static_cast<std::ptrdiff_t>(m_localCount), std::move(b));
      ++m_localCount;
    }
    refresh();
    return true;
  }

  void BindingStore::remove(std::size_t index) {
    if (!isDefault(index)) {
      m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(index));
      --m_localCount;
      refresh();
    }
  }

  void BindingStore::reset() {
    m_localCount = 0;
    refresh();
  }

  const DefaultBinding* BindingStore::defaultFor(std::size_t index) const {
    const auto& item = m_items.at(index);
    const auto it = std::ranges::find_if(m_defaults, [&](const auto& entry) {
      return entry.binding.trigger == item.trigger && entry.binding.context == item.context;
    });
    return it == m_defaults.end() ? nullptr : &*it;
  }

  void BindingStore::setDefaults(std::vector<DefaultBinding> bindings) {
    m_defaults = std::move(bindings);
    refresh();
  }

  void BindingStore::setModifier(std::string modifier) {
    m_modKey = std::move(modifier);
    refresh();
  }

  void BindingStore::refresh() {
    // Only the prefix contains overrides. Resetting one reveals the matching packaged shortcut.
    m_items.resize(m_localCount);
    if (m_defaults.empty()) {
      return;
    }
    std::set<std::pair<std::string, std::string>> seen;
    auto unique = [&](const Binding& b) {
      return seen.emplace(b.context, canonicalTrigger(b.trigger, m_modKey).value_or(b.trigger)).second;
    };
    for (const auto& binding : local()) {
      unique(binding);
    }
    for (const auto& entry : m_defaults) {
      if (unique(entry.binding)) {
        m_items.push_back(entry.binding);
      }
    }
  }
} // namespace pollen
