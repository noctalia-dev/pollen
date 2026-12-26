#pragma once

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pollen {
  inline constexpr std::string_view kDesktopCommand = "spawn pollen-msg ";

  struct ActionToggle {
    std::string_view name, flag, labelKey, hintKey;
    bool defaultChecked = false;

    std::optional<bool> checked(std::string_view command) const;
    std::string command(bool checked, std::string_view current = {}) const;
    std::string title(bool checked) const;
  };

  struct ActionInfo {
    std::string name, arguments, description, group;
    // Whether a new shortcut for this desktop command keeps firing while its keys are held.
    bool repeats = false;

    std::string title() const;
    std::optional<ActionToggle> toggle() const;
  };
  struct Keybind {
    std::string trigger, action, release, context, nextSubmap;
    bool repeat = true, allowLocked = false, allowInhibited = false;
    int cooldownMs = 0;
    bool usesAdvancedOptions() const;
    bool operator==(const Keybind&) const = default;
  };
  // What Umbriel can run, followed by the desktop commands that Settings lists as actions.
  const std::vector<ActionInfo>& actions();
  // Umbriel owns its action list and sends it once. Replacing it invalidates every ActionInfo pointer.
  void loadActions(std::vector<ActionInfo> umbriel);
  bool actionsLoaded();
  // The categories of the known actions, in display order after "All".
  std::vector<std::string> actionGroups();
  const ActionInfo* findAction(std::string_view name);
  std::vector<const ActionInfo*> matchingActions(std::string_view query, std::string_view group);
  std::string keybindActionLabel(const Keybind& keybind);
  std::string keybindGroup(const Keybind& keybind);
  std::string actionLabel(std::string_view action);
  std::string keybindLabel(std::string_view trigger);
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
  bool keybindMatches(const Keybind& b, std::string_view query);

  struct DefaultKeybind {
    Keybind keybind;
    bool requiresPress = false;
  };

  class KeybindStore {
  public:
    const std::vector<Keybind>& items() const { return m_items; }
    std::vector<std::string> submaps(const Keybind& draft) const;
    std::optional<std::string>
    conflict(std::string_view keys, std::string_view context, std::optional<std::size_t> editing = {}) const;
    std::optional<std::string> validate(const Keybind& b, std::optional<std::size_t> editing = {}) const;
    bool save(Keybind b, std::optional<std::size_t> editing = {});
    void remove(std::size_t index);
    void load(std::vector<Keybind> local, std::vector<DefaultKeybind> defaults, std::string_view modifier);
    const std::vector<Keybind>& unbound() const { return m_unbound; }
    std::map<std::size_t, std::size_t> overlaps(std::string_view modifier) const;
    void retargetScratchpad(std::string_view from, std::string_view to);
    const DefaultKeybind* defaultFor(std::size_t index) const;
    bool hasDefault(std::size_t index) const { return defaultFor(index) != nullptr; }
    void setModifier(std::string modifier) {
      m_modKey = std::move(modifier);
      refresh();
    }
    bool isDefault(std::size_t index) const { return index >= m_localCount; }
    std::span<const Keybind> local() const { return {m_items.data(), m_localCount}; }
    void reset();
    bool changed() const { return m_localCount != 0 || !m_unbound.empty(); }

  private:
    bool sameChord(const Keybind& a, const Keybind& b) const;
    void refresh();
    std::string m_modKey = "Super";
    std::size_t m_localCount = 0;
    std::vector<Keybind> m_items, m_unbound;
    std::vector<DefaultKeybind> m_defaults;
  };
} // namespace pollen
