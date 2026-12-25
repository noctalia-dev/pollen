#pragma once

#include "features/keybinds/keybinds.h"

// A few of the actions Umbriel reports, in the order it sends them.
inline std::vector<pollen::ActionInfo> umbrielActions() {
  return {
      {"spawn", "<cmd...>", "Run a command with a launch activation token", "Apps"},
      {"screencast-clear", "", "Pause the screencast and stop following", "Screencasting"},
      {"screenshot-region", "[--pipe <command>]", "Select a region of the desktop", "Screenshots"},
      {"window-focus-left", "", "Focus the window to the left", "Focus"},
      {"window-close", "[<window-id>]", "Close the focused window, or the given window", "Windows"},
      {"scratchpad-toggle", "[<scratchpad>]", "Show or hide the selected scratchpad windows", "Scratchpad"},
      {"window-move-to-workspace", "<name> [--create] | --index <1-64> [--output <output>]",
       "Move the focused window to the selected workspace", "Workspaces"},
      {"workspace-switch", "<name> [--create] [--pull] | --index <1-64> [--output <output>]",
       "Switch to the selected workspace", "Workspaces"},
      {"overview-close", "", "Close the workspace overview or window spread", "Overview"},
      {"overview-open", "[spread]", "Open the workspace overview, or the window spread", "Overview"},
      {"overview-toggle", "[spread]", "Open or close the workspace overview, or the window spread", "Overview"},
      {"window-switcher-close", "", "Cancel window switching", "Overview"},
      {"window-switcher-cycle", "[all|output|workspace|current] [reverse]", "Cycle through windows in the switcher",
       "Overview"},
      {"window-switcher-hold", "[all|output|workspace|current] [reverse]",
       "Switch windows when the modifier is released", "Overview"},
      {"session-quit", "[skip-confirmation]", "Quit the session, confirming first unless told to skip", "System"},
      {"submap", "<name>", "Enter a submap layer, or leave one with 'reset'", "System"},
  };
}
