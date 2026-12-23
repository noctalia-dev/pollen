#include "ipc/ipc_service.h"
#include "recording/recorder_service.h"

#include <utility>

namespace {
  using State = RecorderService::State;
  using Backend = RecorderService::Backend;

  std::string_view stateName(State state) {
    switch (state) {
    case State::Idle:
      return "idle";
    case State::Starting:
      return "starting";
    case State::Recording:
      return "recording";
    case State::Paused:
      return "paused";
    case State::Stopping:
      return "stopping";
    }
    std::unreachable();
  }
} // namespace

void RecorderService::registerIpc(IpcService& ipc) {
  namespace msg = pollen::desktop::cli::msg;
  auto bind = [&](const pollen::desktop::cli::Command& command, auto action) {
    ipc.bind(command, [action](const IpcService::Args&) -> IpcService::Result {
      if (auto result = action(); !result) {
        return std::unexpected(result.error());
      }
      return {};
    });
  };
  bind(msg::recordingStart, [this] { return start(); });
  bind(msg::recordingStop, [this] { return stop(); });
  bind(msg::recordingToggle, [this] { return toggle(); });
  bind(msg::recordingPause, [this] { return setPaused(true); });
  bind(msg::recordingPauseToggle, [this] { return setPaused(status().state != State::Paused); });
  bind(msg::recordingResume, [this] { return setPaused(false); });
  ipc.bind(msg::recordingStatus, [this](const IpcService::Args&) -> IpcService::Result {
    const auto snapshot = status();
    nlohmann::json result{
        {"state", stateName(snapshot.state)},
        {"available", available()},
        {"elapsed_seconds", snapshot.elapsed.count()},
        {"last_file", snapshot.lastFile},
        {"error", snapshot.error}
    };
    if (snapshot.backend != Backend::Unknown) {
      result["backend"] = snapshot.backend == Backend::Ipc ? "ipc" : "signals";
    }
    return result;
  });
}
