#include "bindings.h"

#include "core/input/key_chord.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <sstream>

namespace pollen {
  namespace {
#include "bindings_data.inc"

    std::string lower(std::string_view raw) {
      std::string result(raw);
      std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return result;
    }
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
      return "Open launcher";
    }
    if (action == "spawn kitty") {
      return "Open terminal";
    }
    if (action.starts_with("spawn noctalia msg volume-")) {
      return human(action.substr(19));
    }
    if (action.starts_with("spawn noctalia msg brightness-")) {
      return human(action.substr(19));
    }
    if (action.starts_with("spawn noctalia msg media ")) {
      return "Media " + std::string(action.substr(25));
    }
    if (action.starts_with("workspace-switch --index ")) {
      return "Switch to workspace " + std::string(action.substr(25));
    }
    if (action.starts_with("window-move-to-workspace --index ")) {
      return "Move window to workspace "
          + std::string(action.substr(std::string_view("window-move-to-workspace --index ").size()));
    }
    if (action.starts_with("spawn ")) {
      return "Launch " + std::string(action.substr(6));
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
    auto raw = lower(trigger);
    raw.erase(std::remove_if(raw.begin(), raw.end(), [](unsigned char c) { return std::isspace(c) != 0; }), raw.end());
    if (raw.empty()) {
      return {};
    }
    std::vector<std::string> tokens;
    std::istringstream stream(raw);
    for (std::string t; std::getline(stream, t, '+');) {
      tokens.push_back(t);
    }
    if (tokens.empty() || std::ranges::any_of(tokens, [](const auto& t) { return t.empty(); }) || raw.back() == '+') {
      return {};
    }
    auto modifier = [](std::string s) -> std::optional<std::string> {
      if (s == "mod" || s == "logo" || s == "win" || s == "super") {
        return "super";
      }
      if (s == "control" || s == "ctrl") {
        return "ctrl";
      }
      if (s == "alt" || s == "shift") {
        return s;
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
      std::string result = "tap:";
      for (auto& mod : mods) {
        result += mod + "+";
      }
      return result;
    }
    if (last.starts_with("wheel") || last.starts_with("mouse")) {
      static const std::vector<std::string> special{"wheelup",     "wheeldown", "wheelleft",
                                                    "wheelright",  "mouseleft", "mouseright",
                                                    "mousemiddle", "mouseback", "mouseforward"};
      if (mods.empty() || !std::ranges::contains(special, last)) {
        return {};
      }
      std::ranges::sort(mods);
      std::string result;
      for (auto& m : mods) {
        result += m + "+";
      }
      return result + last;
    }
    std::string spec;
    for (auto& m : mods) {
      spec += m + "+";
    }
    spec += last;
    auto chord = parseKeyChordSpec(spec, true);
    if (!chord) {
      return {};
    }
    return lower(keyChordToString(*chord));
  }
  bool bindingMatches(const Binding& b, std::string_view query) {
    std::istringstream terms(lower(query));
    const std::string searchable = lower(
        bindingLabel(b) + " " + b.trigger + " " + b.action + " " + b.release + " " + b.context + " " + bindingGroup(b)
    );
    for (std::string term; terms >> term;) {
      if (!searchable.contains(term)) {
        return false;
      }
    }
    return true;
  }
  std::optional<std::string> BindingStore::validate(const Binding& b, std::optional<std::size_t> editing) const {
    const auto trigger = canonicalTrigger(b.trigger);
    if (!trigger) {
      return "Enter a valid key, modifier tap, or modified mouse/wheel chord.";
    }
    if (b.action.empty() && b.release.empty()) {
      return "Choose at least one press or release action.";
    }
    if (!actionValid(b.action) || !actionValid(b.release)) {
      return "Choose an existing action and include its required arguments.";
    }
    if (b.cooldownMs < 0 || b.cooldownMs > 3600000) {
      return "Cooldown must be between 0 and 3600000 ms.";
    }
    if (editing && *editing >= m_items.size()) {
      return "The binding no longer exists.";
    }
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      if ((!editing || i != *editing)
          && m_items[i].context == b.context
          && canonicalTrigger(m_items[i].trigger) == trigger) {
        return "This trigger is already assigned to " + bindingLabel(m_items[i]) + ".";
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
