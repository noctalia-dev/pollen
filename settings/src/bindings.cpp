#include "bindings.h"

#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <ranges>

namespace pollen {
  namespace {
#include "bindings_data.inc"

    const ActionInfo* findAction(std::string_view name) {
      const auto it = std::ranges::find(kActions, name, &ActionInfo::name);
      return it == kActions.end() ? nullptr : &*it;
    }
    std::string human(std::string_view raw) {
      std::string value(raw);
      std::ranges::replace(value, '-', ' ');
      if (!value.empty()) {
        value[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(value[0])));
      }
      return value;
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
      // A command with required arguments must have an argument. The mock never
      // executes or attempts to resolve application commands.
      if (spec->arguments.starts_with('<') && !action.contains(' ')) {
        return false;
      }
      return true;
    }
  } // namespace

  const std::vector<ActionInfo>& actions() { return kActions; }
  const std::vector<Binding>& defaultBindings() { return kBindings; }
  std::string actionName(std::string_view action) { return std::string(action.substr(0, action.find(' '))); }
  std::string actionLabel(std::string_view action) {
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
    return human(actionName(action));
  }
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
  std::optional<std::string> canonicalTrigger(std::string_view trigger) {
    auto raw = StringUtils::toLower(trigger);
    std::erase_if(raw, [](unsigned char c) { return std::isspace(c) != 0; });
    const auto tokens = StringUtils::split(raw, '+');
    if (std::ranges::any_of(tokens, &std::string_view::empty)) {
      return {};
    }
    auto modifier = [](std::string_view s) -> std::optional<std::string> {
      if (s == "mod" || s == "logo" || s == "win" || s == "super") {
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
        bindingLabel(b) + " " + b.trigger + " " + b.action + " " + b.release + " " + b.context + " " + bindingGroup(b)
    );
    return std::ranges::all_of(terms, [&](const auto& term) { return searchable.contains(term); });
  }
  std::optional<std::string> BindingStore::validate(const Binding& b, std::optional<std::size_t> editing) const {
    const auto trigger = canonicalTrigger(b.trigger);
    if (!trigger) {
      return i18n::tr("settings.bindings.invalid-trigger");
    }
    if (b.action.empty() && b.release.empty()) {
      return i18n::tr("settings.bindings.missing-action");
    }
    if (!actionValid(b.action) || !actionValid(b.release)) {
      return i18n::tr("settings.bindings.invalid-action");
    }
    if (b.cooldownMs < 0 || b.cooldownMs > 3600000) {
      return i18n::tr("settings.bindings.invalid-cooldown");
    }
    if (editing && *editing >= m_items.size()) {
      return i18n::tr("settings.bindings.missing-binding");
    }
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      if ((!editing || i != *editing)
          && m_items[i].context == b.context
          && canonicalTrigger(m_items[i].trigger) == trigger) {
        return i18n::tr("settings.bindings.conflict", "name", bindingLabel(m_items[i]));
      }
    }
    return {};
  }
  bool BindingStore::save(Binding b, std::optional<std::size_t> editing) {
    if (validate(b, editing)) {
      return false;
    }
    if (editing) {
      m_items[*editing] = std::move(b);
    } else {
      m_items.push_back(std::move(b));
    }
    return true;
  }
  void BindingStore::remove(std::size_t index) {
    if (index < m_items.size()) {
      m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(index));
    }
  }
} // namespace pollen
