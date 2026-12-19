#pragma once

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pollen {
  struct ActionToggle {
    std::string_view name, flag, labelKey, hintKey;
    bool defaultChecked = false;

    std::optional<bool> checked(std::string_view command) const;
    std::string command(bool checked) const;
    std::string title(bool checked) const;
  };

  struct ActionInfo {
    std::string name, arguments, description, group;

    std::string title() const;
    std::optional<ActionToggle> toggle() const;
  };

  struct Binding {
    std::string trigger, action, release, context, nextSubmap;
    bool repeat = true, allowLocked = false, allowInhibited = false;
    int cooldownMs = 0;
    bool usesAdvancedOptions() const;
    bool operator==(const Binding&) const = default;
  };

  const std::vector<ActionInfo>& actions();
  const ActionInfo* findAction(std::string_view name);
  std::vector<const ActionInfo*> matchingActions(std::string_view query, std::string_view group);
  std::string bindingLabel(const Binding& binding);
  std::string bindingGroup(const Binding& binding);
  std::string actionLabel(std::string_view action);
  std::string shortcutLabel(std::string_view trigger);
  inline constexpr std::string_view kScratchpadArg = "[<scratchpad>]";
  inline constexpr std::string_view kWorkspaceIndexArg = "--index <1-64>";
  std::string actionName(std::string_view action);
  // No value for other action kinds. An empty target indicates a malformed selector.
  std::optional<std::string> scratchpadTarget(std::string_view command);
  std::string scratchpadCommand(std::string_view action, std::string_view name);
  // Return canonical comparison identity for supported Umbriel triggers. The
  // native session's configured modifier is Super by default, but Mod is retained
  // in the editable representation.
  std::optional<std::string> canonicalTrigger(std::string_view trigger, std::string_view modKey = "Super");
  bool bindingMatches(const Binding& b, std::string_view query);

  struct DefaultBinding {
    Binding binding;
    bool requiresPress = false;
  };

  class BindingStore {
  public:
    const std::vector<Binding>& items() const { return m_items; }

    std::vector<std::string> submaps(const Binding& draft) const;
    std::optional<std::string>
    conflict(std::string_view keys, std::string_view context, std::optional<std::size_t> editing = {}) const;
    std::optional<std::string> validate(const Binding& b, std::optional<std::size_t> editing = {}) const;
    bool save(Binding b, std::optional<std::size_t> editing = {});
    void remove(std::size_t index);
    void load(std::vector<Binding> local, std::vector<DefaultBinding> defaults, std::string_view modifier);

    const std::vector<Binding>& unbound() const { return m_unbound; }

    std::map<std::size_t, std::size_t> overlaps(std::string_view modifier) const;
    void retargetScratchpad(std::string_view from, std::string_view to);
    const DefaultBinding* defaultFor(std::size_t index) const;

    bool hasDefault(std::size_t index) const { return defaultFor(index) != nullptr; }

    void setModifier(std::string modifier) {
      m_modKey = std::move(modifier);
      refresh();
    }

    bool isDefault(std::size_t index) const { return index >= m_localCount; }

    std::span<const Binding> local() const { return {m_items.data(), m_localCount}; }

    void reset();

    bool changed() const { return m_localCount != 0 || !m_unbound.empty(); }

  private:
    bool sameChord(const Binding& a, const Binding& b) const;
    void refresh();
    std::string m_modKey = "Super";
    std::size_t m_localCount = 0;
    std::vector<Binding> m_items, m_unbound;
    std::vector<DefaultBinding> m_defaults;
  };
} // namespace pollen
