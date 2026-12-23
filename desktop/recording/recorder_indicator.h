#pragma once

#include "recording/recorder_service.h"
#include "ui/palette.h"

#include <utility>

namespace recording {
  struct Indicator {
    const char* icon;
    ColorRole role;
    const char* title;
  };

  constexpr const char* replayGlyph(const RecorderService::Status& status) {
    using State = RecorderService::State;
    if (status.mode != RecorderService::Mode::Replay || status.state == State::Idle) {
      return pollen::desktop::ipc::recording::replayIcon;
    }
    return status.state == State::Replaying && !status.savingReplay ? "device-floppy" : "busy";
  }

  constexpr Indicator indicator(RecorderService::State state, bool available) {
    using State = RecorderService::State;
    switch (state) {
    case State::Idle:
      if (!available) {
        return {"video-off", ColorRole::OnSurfaceVariant, "bar.widgets.recorder.unavailable"};
      }
      return {pollen::desktop::ipc::recording::widgetIcon, ColorRole::OnSurface, "bar.widgets.recorder.idle"};
    case State::Starting:
      return {"busy", ColorRole::Primary, "bar.widgets.recorder.starting"};
    case State::Recording:
      return {"player-record-filled", ColorRole::Error, "bar.widgets.recorder.recording"};
    case State::Paused:
      return {"media-pause", ColorRole::Tertiary, "bar.widgets.recorder.paused"};
    case State::Replaying:
      return {pollen::desktop::ipc::recording::replayIcon, ColorRole::Primary, "bar.widgets.recorder.replaying"};
    case State::Stopping:
      return {"device-floppy", ColorRole::Primary, "bar.widgets.recorder.stopping"};
    }
    std::unreachable();
  }
} // namespace recording
