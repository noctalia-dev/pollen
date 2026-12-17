#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pollen {
  struct ActionInfo {
    std::string name, arguments, description, group;
  };
  struct Binding {
    std::string trigger, action, release, context, nextSubmap;
    bool repeat = true, allowLocked = false, allowInhibited = false;
    int cooldownMs = 0;
    bool operator==(const Binding&) const = default;
  };
  const std::vector<ActionInfo>& actions();
  const ActionInfo* findAction(std::string_view name);
  std::vector<const ActionInfo*> matchingActions(std::string_view query, std::string_view group);
  const std::vector<Binding>& defaultBindings();
  std::string bindingLabel(const Binding& binding);
  std::string bindingGroup(const Binding& binding);
  std::string actionLabel(std::string_view action);
  std::string shortcutLabel(std::string_view trigger);
  std::string actionName(std::string_view action);
  // Return canonical comparison identity for supported Umbriel triggers. The
  // native session's configured modifier is Super by default, but Mod is retained
  // in the editable representation.
  std::optional<std::string> canonicalTrigger(std::string_view trigger);
  bool bindingMatches(const Binding& b, std::string_view query);

  class BindingStore {
  public:
    const std::vector<Binding>& items() const { return m_items; }
    std::vector<std::string> submaps(const Binding& draft) const;
    std::optional<std::string> validate(const Binding& b, std::optional<std::size_t> editing = {}) const;
    bool save(Binding b, std::optional<std::size_t> editing = {});
    void remove(std::size_t index);
    void reset() { m_items = defaultBindings(); }
    bool changed() const { return m_items != defaultBindings(); }

  private:
    std::vector<Binding> m_items = defaultBindings();
  };
} // namespace pollen
