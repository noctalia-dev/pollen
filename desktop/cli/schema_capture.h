#pragma once

#include "cli/schema.h"
#include "pollen-desktop-ipc/commands.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace pollen::desktop::cli {

  inline constexpr std::array kMsgAnnotatePositionals{
      Positional{"path", "Image file to annotate instead of the live screen", {}, false, false, true, Completion::Path},
  };

  inline constexpr std::array kMsgScreenshotOutputPositionals{
      Positional{
          "output", "Monitor connector or description; the focused monitor when omitted", {}, false, false, true
      },
  };

  inline constexpr std::array<std::string_view, 4> kMsgScreenshotFormatChoices{"png", "jpeg", "webp", "jxl"};
  inline constexpr std::array kMsgScreenshotFlags{
      Flag{"--save-to-file", {}, {}, "Set save_to_file = true for this call", {}, {}, false, false},
      Flag{"--no-save-to-file", {}, {}, "Set save_to_file = false for this call", {}, {}, false, false},
      Flag{"--copy-to-clipboard", {}, {}, "Set copy_to_clipboard = true for this call", {}, {}, false, false},
      Flag{"--no-copy-to-clipboard", {}, {}, "Set copy_to_clipboard = false for this call", {}, {}, false, false},
      Flag{"--pipe-to-command", {}, {}, "Set pipe_to_command = true for this call", {}, {}, false, false},
      Flag{"--no-pipe-to-command", {}, {}, "Set pipe_to_command = false for this call", {}, {}, false, false},
      Flag{"--freeze-screen", {}, {}, "Set freeze_screen = true for this call", {}, {}, false, false},
      Flag{"--no-freeze-screen", {}, {}, "Set freeze_screen = false for this call", {}, {}, false, false},
      Flag{"--confirm-region", {}, {}, "Set confirm_region = true for this call", {}, {}, false, false},
      Flag{"--no-confirm-region", {}, {}, "Set confirm_region = false for this call", {}, {}, false, false},
      Flag{"--remember-last-region", {}, {}, "Set remember_last_region = true for this call", {}, {}, false, false},
      Flag{"--no-remember-last-region", {}, {}, "Set remember_last_region = false for this call", {}, {}, false, false},
      Flag{"--show-cursor", {}, {}, "Set show_cursor = true for this call", {}, {}, false, false},
      Flag{"--no-show-cursor", {}, {}, "Set show_cursor = false for this call", {}, {}, false, false},
      Flag{ipc::cmd::annotateFlag, {}, {}, "Set annotate = true for this call", {}, {}, false, false},
      Flag{"--no-annotate", {}, {}, "Set annotate = false for this call", {}, {}, false, false},
      Flag{
          "--skip-annotate-on-copy-save",
          {},
          {},
          "Set skip_annotate_on_copy_save = true for this call",
          {},
          {},
          false,
          false
      },
      Flag{
          "--no-skip-annotate-on-copy-save",
          {},
          {},
          "Set skip_annotate_on_copy_save = false for this call",
          {},
          {},
          false,
          false
      },
      Flag{
          "--pipe-command", {}, "<command>", "Set pipe_command for this call", {}, {}, false, false, Completion::Command
      },
      Flag{
          .longName = "--directory",
          .valueName = "<dir>",
          .description = "Set directory for this call; relative paths resolve against the caller's directory",
          .completion = Completion::Path
      },
      Flag{"--filename-pattern", {}, "<pattern>", "Set filename_pattern for this call", {}, {}, false, false},
      Flag{"--append-mode-suffix", {}, {}, "Set append_mode_suffix = true for this call", {}, {}, false, false},
      Flag{"--no-append-mode-suffix", {}, {}, "Set append_mode_suffix = false for this call", {}, {}, false, false},
      Flag{"--format", {}, "<format>", "Set format for this call", kMsgScreenshotFormatChoices, {}, false, false},
      Flag{"--quality", {}, "<1-100>", "Set quality for this call", {}, {}, false, false},
  };

  inline constexpr std::string_view kMsgScreenshotPickFlag = "--pick";
  inline constexpr auto kMsgScreenshotOutputFlags = [] {
    std::array<Flag, kMsgScreenshotFlags.size() + 1> flags{};
    flags.front() = {.longName = kMsgScreenshotPickFlag, .description = "Click the monitor to capture"};
    std::ranges::copy(kMsgScreenshotFlags, flags.begin() + 1);
    return flags;
  }();

  namespace msg {
    inline constexpr Command annotate{
        ipc::cmd::annotate,
        "Draw on the screen over running apps, or annotate an image file; press Z or the Freeze button to capture the "
        "background",
        {},
        {},
        kMsgScreenshotFlags,
        kMsgAnnotatePositionals,
        {},
        false
    };
    inline constexpr Command colorPick{
        ipc::cmd::colorPick, "Pick a color from the screen and copy its hex value", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingPause{
        ipc::cmd::recordingPause, "Pause the current screen recording", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingPauseToggle{
        ipc::cmd::recordingPauseToggle, "Pause or resume the current screen recording", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingResume{
        ipc::cmd::recordingResume, "Resume a paused screen recording", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingStart{
        ipc::cmd::recordingStart, "Choose what to record with the desktop portal", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingStatus{
        "recording-status", "Show the recording state, elapsed time and last saved file", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingStop{
        ipc::cmd::recordingStop, "Save the screen recording or cancel source selection", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command recordingToggle{
        ipc::cmd::recordingToggle, "Start or stop a screen recording", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command replaySave{
        ipc::cmd::replaySave, "Save a clip and keep buffering", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command replayStart{
        ipc::cmd::replayStart, "Choose a source and start Instant Replay", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command replayStop{
        ipc::cmd::replayStop, "Stop Instant Replay without saving another clip", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command replayToggle{
        ipc::cmd::replayToggle, "Start or stop Instant Replay", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command screenshotAll{
        "screenshot-all", "Capture all monitors in one image", {}, {}, kMsgScreenshotFlags, {}, {}, false
    };
    inline constexpr Command screenshotAnnotate{
        ipc::cmd::screenshotAnnotate,
        "Freeze the screen and annotate it, then copy or save",
        {},
        {},
        kMsgScreenshotFlags,
        {},
        {},
        false
    };
    inline constexpr Command screenshotOutput{
        ipc::cmd::screenshotOutput, "Capture the focused or named monitor", {}, {},
        kMsgScreenshotOutputFlags,  kMsgScreenshotOutputPositionals,        {}, false
    };
    inline constexpr Command screenshotRegion{ipc::cmd::screenshotRegion,
                                              "Start an interactive region screenshot",
                                              {},
                                              {},
                                              kMsgScreenshotFlags,
                                              {},
                                              {},
                                              false};
    inline constexpr Command screenshotWindow{
        "screenshot-window", "Capture the focused window", {}, {}, kMsgScreenshotFlags, {}, {}, false
    };
  } // namespace msg
} // namespace pollen::desktop::cli
