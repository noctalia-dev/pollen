#include "features/shortcuts/shortcuts.h"

#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <ranges>
#include <set>
#include <tuple>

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
      if (const auto option = spec->toggle()) {
        return option->checked(action).has_value();
      }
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

  std::optional<bool> ActionToggle::checked(std::string_view command) const {
    const auto words = StringUtils::splitShellWords(command);
    if (!words || words->empty() || words->front() != name || words->size() > 2) {
      return {};
    }
    if (words->size() == 1 || words->back().empty()) {
      return defaultChecked;
    }
    if (words->back() != flag) {
      return {};
    }
    return !defaultChecked;
  }

  std::string ActionToggle::command(bool checked) const {
    return checked == defaultChecked ? std::string(name) : std::format("{} {}", name, flag);
  }

  std::string ActionToggle::title(bool checked) const {
    auto key = std::format("settings.bindings.actions.{}", name);
    if (checked != defaultChecked) {
      key += std::format("-{}", flag);
    } else if (flag == "spread") {
      key += "-workspace";
    }
    return i18n::tr(key);
  }

  std::optional<ActionToggle> ActionInfo::toggle() const {
    if (arguments == "[spread]") {
      return ActionToggle{name, "spread", "settings.bindings.spread", "settings.bindings.spread-hint"};
    }
    if (arguments == "[skip-confirmation]") {
      return ActionToggle{
          name, "skip-confirmation", "settings.bindings.confirm-logout", "settings.bindings.confirm-logout-hint", true
      };
    }
    return {};
  }

  std::string ActionInfo::title() const { return i18n::tr("settings.bindings.actions." + name); }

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
      auto keywords = action.name + " " + action.title() + " " + action.description + " " + action.group;
      if (const auto option = action.toggle()) {
        keywords += std::format(
            " {} {} {} {}", option->flag, i18n::tr(option->labelKey), option->title(true), option->title(false)
        );
      }
      const auto searchable = StringUtils::normalizeForSearch(keywords);
      if (std::ranges::all_of(terms, [&](const auto& term) { return searchable.contains(term); })) {
        matches.push_back(&action);
      }
    }
    // Enter chooses the first result. An exact command should beat a longer name containing it.
    std::ranges::stable_partition(matches, [&](const auto* action) { return action->name == normalized; });
    // Keep each category together in first-match order, including after an exact match.
    if (group == "All") {
      auto first = matches.begin();
      while (first != matches.end()) {
        const auto& category = (*first)->group;
        first =
            std::stable_partition(first, matches.end(), [&](const auto* action) { return action->group == category; });
      }
    }
    return matches;
  }

  std::string actionName(std::string_view action) {
    return std::string(action.substr(0, action.find_first_of(" \t\n\r")));
  }

  bool Binding::usesAdvancedOptions() const {
    return allowLocked
        || allowInhibited
        || cooldownMs != 0
        || !context.empty()
        || !nextSubmap.empty()
        || actionName(action) == "submap"
        || actionName(release) == "submap";
  }

  std::optional<std::string> scratchpadTarget(std::string_view command) {
    const auto* action = findAction(actionName(command));
    if (!action || action->arguments != kScratchpadArg) {
      return {};
    }
    const auto words = StringUtils::splitShellWords(command);
    if (!words || words->empty() || words->size() > 2 || (words->size() == 2 && words->back().starts_with("--"))) {
      return std::string{};
    }
    return words->size() == 1 ? "default" : words->back();
  }

  std::string scratchpadCommand(std::string_view action, std::string_view name) {
    auto command = actionName(action);
    if (name != "default") {
      command += ' ';
      command += name.find_first_of(" \t\n\r\"'\\") == std::string_view::npos ? std::string(name)
                                                                              : StringUtils::quoteDouble(name);
    }
    return command;
  }

  std::string actionLabel(std::string_view action) {
    const auto name = actionName(action);
    if (action == "spawn kitty") {
      return i18n::tr("settings.bindings.terminal");
    }
    constexpr std::string_view desktop = "spawn noctalia msg ";
    if (action.starts_with(desktop)) {
      const auto command = action.substr(desktop.size());
      const auto label = i18n::Service::instance().lookup(
          "settings.bindings.desktop-actions." + StringUtils::replaceAll(command, " ", "-")
      );
      if (!label.empty()) {
        return std::string(label);
      }
      if (command.starts_with("volume-") || command.starts_with("brightness-") || command.starts_with("media ")) {
        return human(command);
      }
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
      if (const auto option = info->toggle()) {
        if (const auto checked = option->checked(action)) {
          return option->title(*checked);
        }
      }
      if (auto target = scratchpadTarget(action); target && *target != "default" && !target->empty()) {
        return info->title() + " · " + *target;
      }
      return info->title();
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

  namespace {
    // Umbriel keeps Mod separate in its config and ORs the physical modifiers at dispatch.
    // The trigger tests in model_test cover both identities.
    std::optional<std::string> parseTrigger(std::string_view trigger, std::optional<std::string_view> modKey) {
      auto raw = StringUtils::toLower(trigger);
      std::erase_if(raw, [](unsigned char c) { return std::isspace(c) != 0; });
      const auto tokens = StringUtils::split(raw, '+');
      if (tokens.empty() || std::ranges::any_of(tokens, &std::string_view::empty)) {
        return {};
      }
      bool useMod = false;
      std::vector<std::string> mods;
      bool tap = true;
      for (std::size_t i = 0; i < tokens.size(); ++i) {
        auto token = tokens[i];
        if (token == "mod") {
          if (useMod) {
            return {};
          }
          useMod = true;
          continue;
        }
        if (token == "logo" || token == "win") {
          token = "super";
        }
        if (token == "control") {
          token = "ctrl";
        }
        if (token != "super" && token != "ctrl" && token != "alt" && token != "shift") {
          if (i + 1 != tokens.size()) {
            return {};
          }
          tap = false;
          break;
        }
        if (std::ranges::contains(mods, token)) {
          return {};
        }
        mods.emplace_back(token);
      }
      const std::string prefix = useMod && !modKey ? "mod:" : "";
      if (useMod && modKey) {
        auto key = *modKey == "Automatic" ? "super" : StringUtils::toLower(*modKey);
        if (!std::ranges::contains(mods, key)) {
          mods.push_back(std::move(key));
        }
      }
      if (tap) {
        std::ranges::sort(mods);
        return prefix + "tap:" + StringUtils::join(mods, "+") + "+";
      }
      auto last = tokens.back();
      if (last.starts_with("wheel") || last.starts_with("mouse")) {
        static const std::vector<std::string> special{"wheelup",     "wheeldown", "wheelleft",
                                                      "wheelright",  "mouseleft", "mouseright",
                                                      "mousemiddle", "mouseback", "mouseforward"};
        if ((!useMod && mods.empty()) || !std::ranges::contains(special, last)) {
          return {};
        }
        std::ranges::sort(mods);
        return prefix + StringUtils::join(mods, "+") + "+" + std::string(last);
      }
      mods.emplace_back(last);
      auto chord = parseKeyChordSpec(StringUtils::join(mods, "+"), true);
      if (!chord) {
        return {};
      }
      return prefix + StringUtils::toLower(keyChordToString(*chord));
    }
  } // namespace

  std::optional<std::string> canonicalTrigger(std::string_view trigger, std::string_view modKey) {
    return parseTrigger(trigger, modKey);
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
        + (b.release.empty() ? "" : actionLabel(b.release))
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
    if (editing
        && *editing < m_items.size()
        && m_items[*editing].trigger == keys
        && m_items[*editing].context == context) {
      return {};
    }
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
      if (const auto* base = defaultFor(*editing);
          base && sameChord(b, base->binding) && base->requiresPress && b.action.empty()) {
        return i18n::tr("settings.bindings.default-press");
      }
    }
    return {};
  }

  bool BindingStore::save(Binding b, std::optional<std::size_t> editing) {
    if (validate(b, editing)) {
      return false;
    }
    if (editing) {
      const auto& before = m_items[*editing];
      if (!sameChord(before, b) && hasDefault(*editing)) {
        m_unbound.push_back({.trigger = before.trigger, .action = "unbind", .context = before.context});
      }
      if (!isDefault(*editing)) {
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(*editing));
        --m_localCount;
      }
    }
    std::erase_if(m_unbound, [&](const Binding& old) { return sameChord(old, b); });
    if (!std::ranges::contains(m_defaults, b, &DefaultBinding::binding)) {
      m_items.insert(m_items.begin() + static_cast<std::ptrdiff_t>(m_localCount), std::move(b));
      ++m_localCount;
    }
    refresh();
    return true;
  }

  void BindingStore::remove(std::size_t index) {
    if (index >= m_items.size()) {
      return;
    }
    if (isDefault(index)) {
      const auto& original = m_items[index];
      m_unbound.push_back({.trigger = original.trigger, .action = "unbind", .context = original.context});
    } else {
      m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(index));
      --m_localCount;
    }
    refresh();
  }

  void BindingStore::reset() {
    m_localCount = 0;
    m_unbound.clear();
    refresh();
  }

  bool BindingStore::sameChord(const Binding& a, const Binding& b) const {
    if (a.context != b.context) {
      return false;
    }
    if (a.trigger == b.trigger) {
      return true;
    }
    const auto key = canonicalTrigger(a.trigger, m_modKey);
    return key && key == canonicalTrigger(b.trigger, m_modKey);
  }

  const DefaultBinding* BindingStore::defaultFor(std::size_t index) const {
    const auto& item = m_items.at(index);
    const auto it = std::ranges::find_if(m_defaults, [&](const auto& entry) { return sameChord(entry.binding, item); });
    return it == m_defaults.end() ? nullptr : &*it;
  }

  void BindingStore::load(std::vector<Binding> local, std::vector<DefaultBinding> defaults, std::string_view modifier) {
    m_modKey = modifier;
    m_unbound.clear();
    m_items.clear();
    for (auto& entry : local) {
      (entry.action == "unbind" ? m_unbound : m_items).push_back(std::move(entry));
    }
    m_localCount = m_items.size();
    m_defaults = std::move(defaults);
    refresh();
  }

  std::map<std::size_t, std::size_t> BindingStore::overlaps(std::string_view modifier) const {
    std::map<std::tuple<std::string, std::string, bool>, std::size_t> seen;
    std::map<std::size_t, std::size_t> matches;
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      const auto& item = m_items[i];
      const auto trigger = canonicalTrigger(item.trigger, modifier);
      if (!trigger) {
        continue;
      }
      for (bool release : {false, true}) {
        if ((release ? item.release : item.action).empty()) {
          continue;
        }
        const auto [it, inserted] = seen.try_emplace(std::tuple{item.context, *trigger, release}, i);
        if (!inserted) {
          matches.try_emplace(it->second, i);
          matches.try_emplace(i, it->second);
        }
      }
    }
    return matches;
  }

  void BindingStore::retargetScratchpad(std::string_view from, std::string_view to) {
    // Rebuild the override list once. Saving each edit separately would change the remaining row indices.
    std::vector<Binding> edits;
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      auto& item = m_items[i];
      bool changed = false;
      for (auto* command : {&item.action, &item.release}) {
        if (scratchpadTarget(*command) == from) {
          *command = scratchpadCommand(*command, to);
          changed = true;
        }
      }
      if (changed ? !std::ranges::contains(m_defaults, item, &DefaultBinding::binding) : !isDefault(i)) {
        edits.push_back(std::move(item));
      }
    }
    m_items = std::move(edits);
    m_localCount = m_items.size();
    refresh();
  }

  void BindingStore::refresh() {
    m_items.resize(m_localCount);
    for (const auto& entry : m_defaults) {
      const auto matches = [&](const Binding& b) { return sameChord(b, entry.binding); };
      if (entry.binding.action != "unbind"
          && !std::ranges::any_of(local(), matches)
          && !std::ranges::any_of(m_unbound, matches)) {
        m_items.push_back(entry.binding);
      }
    }
  }
} // namespace pollen
