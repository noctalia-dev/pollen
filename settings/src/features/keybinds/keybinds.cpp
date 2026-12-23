#include "features/keybinds/keybinds.h"

#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/commands.h"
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
    namespace cmd = desktop::ipc::cmd;

    ActionInfo captureAction(std::string_view verb) {
      return {
          std::string(kDesktopCommand) + std::string(verb), "",
          verb.starts_with("replay-") ? "Instant replay clip" : "Screen recorder", "Screencasting"
      };
    }

    const std::vector<ActionInfo> kActions{
        {"cheatsheet-close", "", "Hide the keybind cheatsheet", "System"},
        {"cheatsheet-open", "", "Show the keybind cheatsheet", "System"},
        {"cheatsheet-toggle", "", "Show or hide the keybind cheatsheet", "System"},
        {"column-center", "", "Center the focused column in the viewport", "Move & size"},
        {"column-focus-first", "", "Focus the first column in the workspace", "Focus"},
        {"column-focus-last", "", "Focus the last column in the workspace", "Focus"},
        {"column-focus-tab", "<index>", "Focus a tab of the focused tab group by its position", "Focus"},
        {"column-focus-tab-next", "", "Focus the next tab in the focused tab group", "Focus"},
        {"column-focus-tab-previous", "", "Focus the previous tab in the focused tab group", "Focus"},
        {"column-hide-tab-bar", "", "Hide the focused tab group's bar; its tabs take the space", "Windows"},
        {"column-move-left", "", "Move the focused column one position left", "Move & size"},
        {"column-move-right", "", "Move the focused column one position right", "Move & size"},
        {"column-move-tab-next", "", "Move the focused tab one place later among its tabs", "Windows"},
        {"column-move-tab-previous", "", "Move the focused tab one place earlier among its tabs", "Windows"},
        {"column-move-to-first", "", "Move the focused column to the first position", "Move & size"},
        {"column-move-to-last", "", "Move the focused column to the last position", "Move & size"},
        {"column-move-to-output-down", "", "Move the focused column to the output below", "Move & size"},
        {"column-move-to-output-left", "", "Move the focused column to the output left", "Move & size"},
        {"column-move-to-output-right", "", "Move the focused column to the output right", "Move & size"},
        {"column-move-to-output-up", "", "Move the focused column to the output above", "Move & size"},
        {"column-move-to-workspace", "<name> [--create] | --index <1-64> [--output <output>]",
         "Move the focused column to the selected workspace", "Workspaces"},
        {"column-move-to-workspace-next", "", "Move the focused column to the next workspace", "Workspaces"},
        {"column-move-to-workspace-previous", "", "Move the focused column to the previous workspace", "Workspaces"},
        {"column-set-display", "<normal|tabbed>", "Show the rows around the focused window as tabs or stacked",
         "Windows"},
        {"column-show-tab-bar", "", "Show the focused tab group's bar", "Windows"},
        {"column-toggle-tab-bar", "", "Show or hide the focused tab group's bar", "Windows"},
        {"column-toggle-tabbed", "", "Tab the rows around the focused window, or stack its tabs", "Windows"},
        {"config-reload", "", "Reload the configuration file", "System"},
        {"cursor-hide", "", "Hide the cursor until pointer activity", "System"},
        {"cursor-show", "", "Show the cursor and restart its inactivity timeout", "System"},
        {"dpms-off", "[<output>]", "Power off one output, or every output when bare", "System"},
        {"dpms-on", "[<output>]", "Power on one output, or every output when bare", "System"},
        {"effect-border-cycle", "[<pool>] [--window <window-id>]", "Cycle the current or named border pool", "System"},
        {"effect-border-reset", "[<window-id>]", "Clear runtime state and resolve configuration", "System"},
        {"effect-border-set", "<name> [--window <window-id>]", "Select a border preset/pool, or suppress with off",
         "System"},
        {"effect-border-toggle", "[<window-id>]", "Toggle border-slot suppression", "System"},
        {"effect-cursor-cycle", "[<pool>]", "Cycle the current or named cursor pool", "System"},
        {"effect-cursor-reset", "", "Clear runtime state and resolve configuration", "System"},
        {"effect-cursor-set", "<name>", "Select a cursor preset/pool, or suppress with off", "System"},
        {"effect-cursor-toggle", "", "Toggle cursor-slot suppression", "System"},
        {"effect-screen-cycle", "[<pool>] [--output <output>]", "Cycle the current or named screen pool", "System"},
        {"effect-screen-reset", "[<output>]", "Clear runtime state and resolve configuration", "System"},
        {"effect-screen-set", "<name> [--output <output>]", "Select a screen preset/pool, or suppress with off",
         "System"},
        {"effect-screen-toggle", "[<output>]", "Toggle screen-slot suppression", "System"},
        {"effect-window-cycle", "[<pool>] [--window <window-id>]", "Cycle the current or named window pool", "System"},
        {"effect-window-reset", "[<window-id>]", "Clear runtime state and resolve configuration", "System"},
        {"effect-window-set", "<name> [--window <window-id>]", "Select a window preset/pool, or suppress with off",
         "System"},
        {"effect-window-toggle", "[<window-id>]", "Toggle window-slot suppression", "System"},
        {"keyboard-layout-next", "", "Switch one keyboard to its next configured layout", "System"},
        {"layout-master-count-decrease", "", "Demote the last master window to the stack", "Move & size"},
        {"layout-master-count-increase", "", "Promote the first stack window to master", "Move & size"},
        {"layout-scroll-down", "", "Scroll the strip toward its end", "Move & size"},
        {"layout-scroll-drag", "", "Pan the strip while the bound button is held", "Move & size"},
        {"layout-scroll-left", "", "Scroll the strip toward its start", "Move & size"},
        {"layout-scroll-right", "", "Scroll the strip toward its end", "Move & size"},
        {"layout-scroll-up", "", "Scroll the strip toward its start", "Move & size"},
        {"layout-toggle-split", "", "Toggle the focused tile's dwindle split direction", "Move & size"},
        {"output-disable", "<output>", "Remove an output from the desktop", "System"},
        {"output-enable", "<output>", "Add an output to the desktop", "System"},
        {"output-focus-down", "", "Focus the output below", "Focus"},
        {"output-focus-left", "", "Focus the output to the left", "Focus"},
        {"output-focus-next", "", "Focus the next output, wrapping around", "Focus"},
        {"output-focus-previous", "", "Focus the previous output, wrapping around", "Focus"},
        {"output-focus-right", "", "Focus the output to the right", "Focus"},
        {"output-focus-up", "", "Focus the output above", "Focus"},
        {"output-sdr-white", "<nits> [--output <output>]", "Set an output's live SDR reference white in cd/m2",
         "System"},
        {"output-toggle", "<output>", "Add or remove an output from the desktop", "System"},
        {"overview-close", "", "Close the workspace overview or window spread", "Overview"},
        {"overview-open", "[spread]", "Open the workspace overview, or the window spread", "Overview"},
        {"overview-toggle", "[spread]", "Open or close the workspace overview, or the window spread", "Overview"},
        {"scratchpad-focus-next", "[<scratchpad>]", "Focus the next visible scratchpad window", "Scratchpad"},
        {"scratchpad-toggle", "[<scratchpad>]", "Show or hide the selected scratchpad windows", "Scratchpad"},
        {"scratchpad-window-cycle", "[<scratchpad>]", "Show the next scratchpad window, or hide the scratchpad",
         "Scratchpad"},
        {"scratchpad-window-cycle-previous", "[<scratchpad>]",
         "Show the previous scratchpad window, or hide the scratchpad", "Scratchpad"},
        {"scratchpad-window-show-next", "[<scratchpad>]", "Show only the next scratchpad window", "Scratchpad"},
        {"scratchpad-window-show-previous", "[<scratchpad>]", "Show only the previous scratchpad window", "Scratchpad"},
        captureAction(cmd::recordingToggle),
        captureAction(cmd::recordingPauseToggle),
        captureAction(cmd::recordingStart),
        captureAction(cmd::recordingStop),
        captureAction(cmd::recordingPause),
        captureAction(cmd::recordingResume),
        captureAction(cmd::replayToggle),
        captureAction(cmd::replaySave),
        captureAction(cmd::replayStart),
        captureAction(cmd::replayStop),
        {"screencast-clear", "", "Pause the screencast and stop following", "Screencasting"},
        {"screencast-follow-output", "", "Follow the focused output", "Screencasting"},
        {"screencast-follow-stop", "", "Stop following and keep the current target", "Screencasting"},
        {"screencast-follow-window", "", "Follow the focused window", "Screencasting"},
        {"screencast-set-output", "[<output>]", "Share the focused output, or the selected output", "Screencasting"},
        {"screencast-set-window", "[<window-id>]", "Share the focused window, or the selected window", "Screencasting"},
        {"session-quit", "[skip-confirmation]", "Quit the session, confirming first unless told to skip", "System"},
        {"shortcuts-inhibit-toggle", "", "Toggle shortcuts inhibition for the focused surface", "System"},
        {"spawn", "<cmd...>", "Run a command with a launch activation token", "Apps"},
        {"spawn-floating", "<cmd...>", "Run a command whose first window opens floating", "Apps"},
        {"submap", "<name>", "Enter a submap layer, or leave one with 'reset'", "System"},
        {"window-center", "", "Center the focused floating window on its output", "Move & size"},
        {"window-clear-region", "", "Restore the window's normal position and size", "Move & size"},
        {"window-close", "[<window-id>]", "Close the focused window, or the given window", "Windows"},
        {"window-consume-from-left", "", "Pull the left column's window into the focused column", "Move & size"},
        {"window-consume-from-right", "", "Pull the right column's window into the focused column", "Move & size"},
        {"window-consume-left", "", "Stack the focused window into the column left", "Move & size"},
        {"window-consume-or-expel-left", "", "Split the window out, or stack it into the column left", "Move & size"},
        {"window-consume-or-expel-right", "", "Split the window out, or stack it into the column right", "Move & size"},
        {"window-consume-right", "", "Stack the focused window into the column right", "Move & size"},
        {"window-cycle-primary-extent", "", "Cycle the focused area's primary extent through presets", "Move & size"},
        {"window-cycle-primary-extent-back", "", "Cycle the primary extent presets in reverse", "Move & size"},
        {"window-cycle-secondary-extent", "", "Cycle the focused area's secondary extent through presets",
         "Move & size"},
        {"window-cycle-secondary-extent-back", "", "Cycle the secondary extent presets in reverse", "Move & size"},
        {"window-focus", "<window-id>", "Focus a window, revealing it from a hidden scratchpad", "Focus"},
        {"window-focus-down", "", "Focus the next window down in the column", "Focus"},
        {"window-focus-last", "", "Focus the previously focused window", "Focus"},
        {"window-focus-left", "", "Focus the window to the left", "Focus"},
        {"window-focus-next", "", "Focus the next window in layout order", "Focus"},
        {"window-focus-or-output-down", "", "Focus down, or the output below at the edge", "Focus"},
        {"window-focus-or-output-left", "", "Focus left, or the output left at the edge", "Focus"},
        {"window-focus-or-output-right", "", "Focus right, or the output right at the edge", "Focus"},
        {"window-focus-or-output-up", "", "Focus up, or the output above at the edge", "Focus"},
        {"window-focus-or-workspace-down", "", "Focus down, or the next workspace at the edge", "Focus"},
        {"window-focus-or-workspace-up", "", "Focus up, or the previous workspace at the edge", "Focus"},
        {"window-focus-previous", "", "Focus the previous window in layout order", "Focus"},
        {"window-focus-right", "", "Focus the window to the right", "Focus"},
        {"window-focus-switch-floating", "", "Focus the last window of the opposite floating state", "Focus"},
        {"window-focus-up", "", "Focus the next window up in the column", "Focus"},
        {"window-focus-warp", "<window-id>", "Focus or reveal a window and warp the cursor to it", "Focus"},
        {"window-kill", "[<window-id>]", "Forcefully close the focused or given window's client", "Windows"},
        {"window-minimize", "[<window-id>]", "Minimize the focused floating window, or the given window", "Windows"},
        {"window-modify-height-down", "<delta>", "Resize the focused window from its bottom edge", "Move & size"},
        {"window-modify-height-up", "<delta>", "Resize the focused window from its top edge", "Move & size"},
        {"window-modify-primary-extent", "<delta>", "Change the focused area's primary extent by a fraction",
         "Move & size"},
        {"window-modify-secondary-extent", "<delta>", "Change the focused area's secondary extent by a fraction",
         "Move & size"},
        {"window-modify-width-left", "<delta>", "Resize the focused column from its left edge", "Move & size"},
        {"window-modify-width-right", "<delta>", "Resize the focused column from its right edge", "Move & size"},
        {"window-move-by", "<delta-x> <delta-y> [--window <window-id>]", "Move the floating window by logical pixels",
         "Move & size"},
        {"window-move-down", "", "Move down in its column, or a float to the bottom edge", "Move & size"},
        {"window-move-left", "", "Move the focused window left, or a float to the left edge", "Move & size"},
        {"window-move-or-output-down", "", "Move down, or the column to the output below", "Move & size"},
        {"window-move-or-output-left", "", "Move the column left, or to the output left", "Move & size"},
        {"window-move-or-output-right", "", "Move the column right, or to the output right", "Move & size"},
        {"window-move-or-output-up", "", "Move up, or the column to the output above", "Move & size"},
        {"window-move-or-workspace-down", "", "Move down, or to the next workspace at the edge", "Move & size"},
        {"window-move-or-workspace-up", "", "Move up, or to the previous workspace at the edge", "Move & size"},
        {"window-move-right", "", "Move the focused window right, or a float to the right edge", "Move & size"},
        {"window-move-to", "<anchor> <x> <y> [--window <window-id>]",
         "Move the floating window to an anchored position", "Move & size"},
        {"window-move-to-output-down", "", "Move the focused window to the output below", "Move & size"},
        {"window-move-to-output-left", "", "Move the focused window to the output left", "Move & size"},
        {"window-move-to-output-next", "", "Move the focused window to the next output", "Move & size"},
        {"window-move-to-output-previous", "", "Move the focused window to the previous output", "Move & size"},
        {"window-move-to-output-right", "", "Move the focused window to the output right", "Move & size"},
        {"window-move-to-output-up", "", "Move the focused window to the output above", "Move & size"},
        {"window-move-to-scratchpad", "[<scratchpad>]", "Move the focused window into a scratchpad", "Scratchpad"},
        {"window-move-to-workspace", "<name> [--create] | --index <1-64> [--output <output>]",
         "Move the focused window to the selected workspace", "Workspaces"},
        {"window-move-to-workspace-next", "", "Move the focused window to the next workspace", "Workspaces"},
        {"window-move-to-workspace-previous", "", "Move the focused window to the previous workspace", "Workspaces"},
        {"window-move-to-workspace-silent", "<name> [--create] | --index <1-64> [--output <output>]",
         "Move the focused window to the selected workspace silently", "Workspaces"},
        {"window-move-to-workspace-silent-next", "", "Move the focused window to the next workspace silently",
         "Workspaces"},
        {"window-move-to-workspace-silent-previous", "", "Move the focused window to the previous workspace silently",
         "Workspaces"},
        {"window-move-up", "", "Move up in its column, or a float to the top edge", "Move & size"},
        {"window-restore-from-scratchpad", "[<scratchpad>]", "Return a scratchpad window to its saved workspace",
         "Scratchpad"},
        {"window-restore-minimized", "", "Restore the latest minimized window on this workspace", "Windows"},
        {"window-set-primary-extent", "<fraction>", "Set the focused area's primary extent fraction", "Move & size"},
        {"window-set-region", "<left|right|top|bottom|top_left|top_right|bottom_left|bottom_right>",
         "Place the stacking window in a half or quarter", "Move & size"},
        {"window-set-secondary-extent", "<fraction>", "Set the focused area's secondary extent fraction",
         "Move & size"},
        {"window-swap-down", "", "Swap with the window below", "Move & size"},
        {"window-swap-left", "", "Swap with the window to the left", "Move & size"},
        {"window-swap-next", "", "Swap with the next window in layout order", "Move & size"},
        {"window-swap-previous", "", "Swap with the previous window in layout order", "Move & size"},
        {"window-swap-right", "", "Swap with the window to the right", "Move & size"},
        {"window-swap-up", "", "Swap with the window above", "Move & size"},
        {"window-switcher-close", "", "Cancel window switching", "Overview"},
        {"window-switcher-cycle", "[all|output|workspace|current] [reverse]", "Cycle through windows in the switcher",
         "Overview"},
        {"window-switcher-hold", "[all|output|workspace|current] [reverse]",
         "Switch windows when the modifier is released", "Overview"},
        {"window-switcher-open", "", "Open the window switcher", "Overview"},
        {"window-toggle-floating", "[<window-id>]", "Float or tile the focused window, or the given window", "Windows"},
        {"window-toggle-fullscreen", "", "Toggle fullscreen or exit a window covering the focus", "Windows"},
        {"window-toggle-maximize", "", "Toggle maximize for the focused window", "Windows"},
        {"window-toggle-maximize-to-edges", "", "Toggle maximize without gaps, struts, or borders", "Windows"},
        {"window-toggle-pinned", "", "Pin the focused window above other windows", "Windows"},
        {"window-toggle-scratchpad", "[<scratchpad>]", "Move the focused window to or from a scratchpad", "Scratchpad"},
        {"window-toggle-windowed-fullscreen", "", "Tell the window it is fullscreen while it keeps its size",
         "Windows"},
        {"workspace-arrange", "<scrolling|dwindle|master>", "Arrange stacking windows with a temporary layout",
         "Workspaces"},
        {"workspace-focus-last", "", "Focus the previously active workspace", "Focus"},
        {"workspace-move-down", "", "Move the focused workspace down the list", "Workspaces"},
        {"workspace-move-to-output", "<destination> [<name> | --index <1-64> [--output <output>]]",
         "Move the active or selected workspace to an output", "Workspaces"},
        {"workspace-move-to-output-down", "", "Move the workspace to the output below", "Workspaces"},
        {"workspace-move-to-output-left", "", "Move the workspace to the output left", "Workspaces"},
        {"workspace-move-to-output-next", "", "Move the workspace to the next output", "Workspaces"},
        {"workspace-move-to-output-previous", "", "Move the workspace to the previous output", "Workspaces"},
        {"workspace-move-to-output-right", "", "Move the workspace to the output right", "Workspaces"},
        {"workspace-move-to-output-up", "", "Move the workspace to the output above", "Workspaces"},
        {"workspace-move-up", "", "Move the focused workspace up the list", "Workspaces"},
        {"workspace-next", "", "Switch to the next workspace on this output", "Workspaces"},
        {"workspace-previous", "", "Switch to the previous workspace on this output", "Workspaces"},
        {"workspace-return-home", "[<name> | --index <1-64> [--output <output>] | --all]",
         "Return a moved workspace to its home output", "Workspaces"},
        {"workspace-set-layout", "<scrolling|dwindle|master|stacking|toggle [mode1 mode2 ...]>",
         "Set the active workspace's layout mode", "Workspaces"},
        {"workspace-swap", "<name> | --index <1-64> [--output <output>]",
         "Swap the active workspace's windows with the selected one", "Workspaces"},
        {"workspace-swap-active-output-down", "", "Swap active workspace windows with the output below", "Workspaces"},
        {"workspace-swap-active-output-left", "", "Swap active workspace windows with the output left", "Workspaces"},
        {"workspace-swap-active-output-next", "", "Swap active workspace windows with the next output", "Workspaces"},
        {"workspace-swap-active-output-previous", "", "Swap active workspace windows with the previous output",
         "Workspaces"},
        {"workspace-swap-active-output-right", "", "Swap active workspace windows with the output right", "Workspaces"},
        {"workspace-swap-active-output-up", "", "Swap active workspace windows with the output above", "Workspaces"},
        {"workspace-switch", "<name> [--create] [--pull] | --index <1-64> [--output <output>]",
         "Switch to the selected workspace", "Workspaces"},
        {"workspace-toggle-show-desktop", "", "Minimize or restore the workspace's floating windows", "Workspaces"},
        {"zoom-in", "", "Magnify the output under the pointer one step", "System"},
        {"zoom-out", "", "Zoom the output under the pointer out one step", "System"},
        {"zoom-reset", "", "Unzoom the output under the pointer", "System"},
    };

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

    bool switcherScope(std::string_view word) {
      return word == "all" || word == "output" || word == "workspace" || word == "current";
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
    if (!words || words->empty() || words->front() != name) {
      return {};
    }
    bool found = false;
    bool scoped = false;
    for (std::size_t i = 1; i < words->size(); ++i) {
      const auto& word = words->at(i);
      if (word == flag && !found) {
        found = true;
      } else if (flag == "reverse" && !scoped && switcherScope(word)) {
        scoped = true;
      } else if (!word.empty() || words->size() != 2) {
        return {};
      }
    }
    return found != defaultChecked;
  }

  std::string ActionToggle::command(bool checked, std::string_view current) const {
    std::string result(name);
    if (flag == "reverse" && !current.empty()) {
      if (const auto words = StringUtils::splitShellWords(current)) {
        if (auto scope = std::ranges::find_if(*words, switcherScope); scope != words->end()) {
          result += ' ';
          result += *scope;
        }
      }
    }
    if (checked != defaultChecked) {
      result += ' ';
      result += flag;
    }
    return result;
  }

  std::string ActionToggle::title(bool checked) const {
    auto key = std::format("settings.keybinds.actions.{}", name);
    if (checked != defaultChecked) {
      key += std::format("-{}", flag);
    } else if (flag == "spread") {
      key += "-workspace";
    }
    return i18n::tr(key);
  }

  std::optional<ActionToggle> ActionInfo::toggle() const {
    if (arguments.ends_with("[reverse]")) {
      return ActionToggle{name, "reverse", "settings.keybinds.reverse", "settings.keybinds.reverse-hint"};
    }
    if (arguments == "[spread]") {
      return ActionToggle{name, "spread", "settings.keybinds.spread", "settings.keybinds.spread-hint"};
    }
    if (arguments == "[skip-confirmation]") {
      return ActionToggle{
          name, "skip-confirmation", "settings.keybinds.confirm-logout", "settings.keybinds.confirm-logout-hint", true
      };
    }
    return {};
  }

  std::string ActionInfo::title() const {
    return name.starts_with(kDesktopCommand) ? actionLabel(name) : i18n::tr("settings.keybinds.actions." + name);
  }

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
    // Keep a selected desktop action distinct from a generic spawn command when editing it.
    if (action.starts_with(kDesktopCommand) && findAction(action)) {
      return std::string(action);
    }
    return std::string(action.substr(0, action.find_first_of(" \t\n\r")));
  }

  bool Keybind::usesAdvancedOptions() const {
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
      return i18n::tr("settings.keybinds.terminal");
    }
    if (action.starts_with(kDesktopCommand)) {
      const auto command = action.substr(kDesktopCommand.size());
      const auto label = i18n::Service::instance().lookup(
          "settings.keybinds.desktop-actions." + StringUtils::replaceAll(command, " ", "-")
      );
      if (!label.empty()) {
        return std::string(label);
      }
      if (command.starts_with("volume-") || command.starts_with("brightness-") || command.starts_with("media-")) {
        return human(command);
      }
    }
    if (action.starts_with("workspace-switch --index ")) {
      return i18n::tr("settings.keybinds.workspace", "index", action.substr(25));
    }
    if (action.starts_with("window-move-to-workspace --index ")) {
      return i18n::tr(
          "settings.keybinds.move", "index", action.substr(std::string_view("window-move-to-workspace --index ").size())
      );
    }
    if (action.starts_with("spawn ")) {
      return i18n::tr("settings.keybinds.launch", "name", action.substr(6));
    }
    if (action.starts_with("submap ")) {
      const auto target = StringUtils::trimView(action.substr(7));
      return target == "reset" ? i18n::tr("settings.keybinds.previous-submap")
                               : i18n::tr("settings.keybinds.switch-named", "name", target);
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

  std::string keybindLabel(std::string_view trigger) { return StringUtils::replaceAll(trigger, "+", " + "); }

  std::string keybindActionLabel(const Keybind& keybind) {
    return actionLabel(keybind.action.empty() ? keybind.release : keybind.action);
  }

  std::string keybindGroup(const Keybind& keybind) {
    if (keybind.action.starts_with("spawn pollen-msg volume-")
        || keybind.action.starts_with("spawn pollen-msg media-")
        || keybind.action.starts_with("spawn pollen-msg brightness-")) {
      return "Media & brightness";
    }
    const auto* info = findAction(actionName(keybind.action.empty() ? keybind.release : keybind.action));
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

  bool keybindMatches(const Keybind& b, std::string_view query) {
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
    const std::string searchable = StringUtils::normalizeForSearch(
        keybindActionLabel(b)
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
        + keybindGroup(b)
    );
    return std::ranges::all_of(terms, [&](const auto& term) { return searchable.contains(term); });
  }

  std::vector<std::string> KeybindStore::submaps(const Keybind& draft) const {
    std::vector<std::string> names;
    const auto add = [&](std::string_view name) {
      if (validSubmapName(name) && !std::ranges::contains(names, name)) {
        names.emplace_back(name);
      }
    };
    const auto collect = [&](const Keybind& b) {
      add(b.context);
      add(b.nextSubmap);
      for (std::string_view command : {std::string_view(b.action), std::string_view(b.release)}) {
        if (command.starts_with("submap ")) {
          add(StringUtils::trimView(command.substr(7)));
        }
      }
    };
    for (const auto& keybind : m_items) {
      collect(keybind);
    }
    collect(draft);
    std::ranges::sort(names);
    return names;
  }

  std::optional<std::string>
  KeybindStore::conflict(std::string_view keys, std::string_view context, std::optional<std::size_t> editing) const {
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
            isDefault(i) ? "settings.keybinds.conflict-inherited" : "settings.keybinds.conflict", "keys",
            keybindLabel(keys)
        );
      }
    }
    return {};
  }

  std::optional<std::string> KeybindStore::validate(const Keybind& b, std::optional<std::size_t> editing) const {
    const auto trigger = canonicalTrigger(b.trigger, m_modKey);
    if (!trigger) {
      return i18n::tr("settings.keybinds.invalid-trigger");
    }
    if (auto issue = conflict(b.trigger, b.context, editing)) {
      return issue;
    }
    if (!b.release.empty()
        && (trigger->starts_with("tap:")
            || trigger->contains("+wheel")
            || actionName(b.release) == "layout-scroll-drag")) {
      return i18n::tr("settings.keybinds.invalid-release");
    }
    if (b.action.empty() && b.release.empty()) {
      return i18n::tr("settings.keybinds.missing-action");
    }
    if (!actionValid(b.action) || !actionValid(b.release)) {
      return i18n::tr("settings.keybinds.invalid-action");
    }
    if ((!b.context.empty() && !validSubmapName(b.context))
        || (!b.nextSubmap.empty() && b.nextSubmap != "reset" && !validSubmapName(b.nextSubmap))) {
      return i18n::tr("settings.keybinds.invalid-submap");
    }
    if (b.cooldownMs < 0 || b.cooldownMs > 3600000) {
      return i18n::tr("settings.keybinds.invalid-cooldown");
    }
    if (editing) {
      if (*editing >= m_items.size()) {
        return i18n::tr("settings.keybinds.missing-keybind");
      }
      if (const auto* base = defaultFor(*editing);
          base && sameChord(b, base->keybind) && base->requiresPress && b.action.empty()) {
        return i18n::tr("settings.keybinds.default-press");
      }
    }
    return {};
  }

  bool KeybindStore::save(Keybind b, std::optional<std::size_t> editing) {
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
    std::erase_if(m_unbound, [&](const Keybind& old) { return sameChord(old, b); });
    if (!std::ranges::contains(m_defaults, b, &DefaultKeybind::keybind)) {
      m_items.insert(m_items.begin() + static_cast<std::ptrdiff_t>(m_localCount), std::move(b));
      ++m_localCount;
    }
    refresh();
    return true;
  }

  void KeybindStore::remove(std::size_t index) {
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

  void KeybindStore::reset() {
    m_localCount = 0;
    m_unbound.clear();
    refresh();
  }

  bool KeybindStore::sameChord(const Keybind& a, const Keybind& b) const {
    if (a.context != b.context) {
      return false;
    }
    if (a.trigger == b.trigger) {
      return true;
    }
    const auto key = canonicalTrigger(a.trigger, m_modKey);
    return key && key == canonicalTrigger(b.trigger, m_modKey);
  }

  const DefaultKeybind* KeybindStore::defaultFor(std::size_t index) const {
    const auto& item = m_items.at(index);
    const auto it = std::ranges::find_if(m_defaults, [&](const auto& entry) { return sameChord(entry.keybind, item); });
    return it == m_defaults.end() ? nullptr : &*it;
  }

  void KeybindStore::load(std::vector<Keybind> local, std::vector<DefaultKeybind> defaults, std::string_view modifier) {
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

  std::map<std::size_t, std::size_t> KeybindStore::overlaps(std::string_view modifier) const {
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

  void KeybindStore::retargetScratchpad(std::string_view from, std::string_view to) {
    // Rebuild the override list once. Saving each edit separately would change the remaining row indices.
    std::vector<Keybind> edits;
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      auto& item = m_items[i];
      bool changed = false;
      for (auto* command : {&item.action, &item.release}) {
        if (scratchpadTarget(*command) == from) {
          *command = scratchpadCommand(*command, to);
          changed = true;
        }
      }
      if (changed ? !std::ranges::contains(m_defaults, item, &DefaultKeybind::keybind) : !isDefault(i)) {
        edits.push_back(std::move(item));
      }
    }
    m_items = std::move(edits);
    m_localCount = m_items.size();
    refresh();
  }

  void KeybindStore::refresh() {
    m_items.resize(m_localCount);
    for (const auto& entry : m_defaults) {
      const auto matches = [&](const Keybind& b) { return sameChord(b, entry.keybind); };
      if (entry.keybind.action != "unbind"
          && !std::ranges::any_of(local(), matches)
          && !std::ranges::any_of(m_unbound, matches)) {
        m_items.push_back(entry.keybind);
      }
    }
  }
} // namespace pollen
