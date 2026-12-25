#include "recording/recorder_service.h"

#include "config/types/enum_option.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "ipc/exchange.h"
#include "recording/recording_output.h"
#include "system/process/line_buffer.h"
#include "system/process/process.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <string_view>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace std::chrono_literals;
  namespace fs = std::filesystem;
  using nlohmann::json;
  using pollen::desktop::RecordingConfig;
  namespace rec = pollen::desktop::ipc::recording;

  constexpr Logger kLog("recording");
  constexpr auto kProgram = "gpu-screen-recorder";

  std::expected<RecorderService::Backend, std::string> probe() {
    // Both releases return 1 for --help. Check the advertised options so distro
    // backports use the right protocol too (desktop-recorder).
    const auto help = process::runSyncWithTimeoutAndOutputLimit({kProgram, "--help"}, 3s, 32 * 1024);
    const auto usage = help.out + help.err;
    if (help.timedOut
        || (help.exitCode != 0 && help.exitCode != 1)
        || !usage.contains("-w ")
        || !usage.contains("portal")) {
      return std::unexpected("gpu-screen-recorder with desktop portal support is required");
    }
    return usage.contains("-ipc ") ? RecorderService::Backend::Ipc : RecorderService::Backend::Signals;
  }

  std::string audioTrack(const RecordingConfig& config) {
    std::string track = config.recordDesktopAudio ? "default_output" : "";
    if (config.recordMicrophone) {
      if (!track.empty()) {
        track += '|';
      }
      track += config.microphoneDevice.empty() ? "default_input" : "device:" + config.microphoneDevice;
    }
    return track;
  }

  std::vector<std::string>
  recordingArguments(const RecordingConfig& config, std::string_view container, const std::string& file, bool replay) {
    auto codec = enumToKey(rec::videoCodecs, config.videoCodec);
    if (config.encoder == rec::Encoder::Cpu || !rec::supportsVideoCodec(container, codec)) {
      codec = enumToKey(rec::videoCodecs, rec::VideoCodec::H264);
    }
    std::vector<std::string> args{
        kProgram,
        "-w",
        "portal",
        "-f",
        std::to_string(config.frameRate),
        "-c",
        std::string(container),
        "-k",
        std::string(codec),
        "-encoder",
        std::string(enumToKey(rec::encoders, config.encoder)),
        "-q",
        std::string(enumToKey(rec::qualities, config.quality)),
        "-fm",
        std::string(enumToKey(rec::frameRateModes, config.frameRateMode)),
    };
    if (auto track = audioTrack(config); !track.empty()) {
      args.insert(
          args.end(), {"-a", std::move(track), "-ac", std::string(enumToKey(rec::audioCodecs, config.audioCodec))}
      );
      if (config.audioBitrate > 0) {
        args.insert(args.end(), {"-ab", std::to_string(config.audioBitrate)});
      }
    }
    args.insert(args.end(), {"-cursor", config.showCursor ? "yes" : "no", "-o", file});
    if (replay) {
      // RAM is the GSR default, including versions before -replay-storage.
      // A clip has to start on a keyframe, so keep them one second apart.
      args.insert(args.end(), {"-r", std::to_string(config.replayDuration), "-keyint", "1", "-v", "yes"});
    }
    return args;
  }

  struct ControlSocket {
    std::string directory;
    std::string path;

    bool prepare() {
      auto pattern = (fs::path(g_get_user_runtime_dir()) / "pollen-gsr-XXXXXX").string();
      if (!::mkdtemp(pattern.data())) {
        return false;
      }
      directory = std::move(pattern);
      path = directory + "/control";
      return path.size() < sizeof(sockaddr_un::sun_path);
    }

    ~ControlSocket() {
      if (!directory.empty()) {
        ::unlink(path.c_str());
        ::rmdir(directory.c_str());
      }
    }

    std::optional<json> send(const json& request, std::chrono::milliseconds timeout) const {
      auto reply = pollen::ipc::exchange(
          "gpu-screen-recorder", path, request.dump() + '\n', std::chrono::steady_clock::now() + timeout, true
      );
      if (!reply) {
        kLog.warn("{}", reply.error());
        return std::nullopt;
      }
      auto response = json::parse(*reply, nullptr, false);
      if (!response.is_object()
          || !response.contains("id")
          || response["id"] != request["id"]
          || !response.contains("result")
          || response["result"] != "ok") {
        return std::nullopt;
      }
      return std::make_optional(std::move(response));
    }
  };

} // namespace

bool RecorderService::available() { return process::commandExists(kProgram); }

RecorderService::Status RecorderService::status() const {
  std::scoped_lock lock(m_mutex);
  return m_status;
}

void RecorderService::setFeedback(Feedback feedback) {
  std::scoped_lock lock(m_mutex);
  m_feedback = std::move(feedback);
}

void RecorderService::setChangeCallback(std::function<void()> callback) {
  std::scoped_lock lock(m_mutex);
  m_onChange = std::move(callback);
}

void RecorderService::updateStatusLocked(State state) {
  // Publish one elapsed value to the bar, Control Center and IPC. The recorder's
  // existing process poll drives the timer, including when no clock is visible.
  const auto now = Clock::now();
  if (m_status.state == State::Recording || m_status.state == State::Replaying) {
    m_elapsed += now - m_since;
  }
  m_since = now;
  if (state == State::Idle) {
    m_elapsed = {};
    m_status.mode = Mode::Recording;
    m_status.replayDuration = {};
    m_status.savingReplay = false;
  }
  auto seconds = std::chrono::duration_cast<std::chrono::seconds>(m_elapsed);
  if (m_status.mode == Mode::Replay) {
    seconds = std::min(seconds, m_status.replayDuration);
  }
  if (m_status.state == state && m_status.elapsed == seconds) {
    return;
  }
  m_status.state = state;
  m_status.elapsed = seconds;
  if (m_onChange) {
    DeferredCall::callLater(m_onChange);
  }
}

void RecorderService::report(Outcome outcome) {
  std::scoped_lock lock(m_mutex);
  if (m_feedback) {
    DeferredCall::callLater([callback = m_feedback, mode = m_status.mode, outcome = std::move(outcome),
                             copy = m_copyToClipboard] { callback(mode, outcome, copy); });
  }
}

RecorderService::Result RecorderService::start(Mode mode) {
  std::scoped_lock lock(m_mutex);
  if (m_status.state != State::Idle) {
    return std::unexpected(
        m_status.mode == Mode::Replay ? "Instant Replay is already active" : "A screen recording is already active"
    );
  }
  if (!available()) {
    return std::unexpected("Install gpu-screen-recorder to record the screen");
  }
  if (m_config.recordMicrophone
      && !m_config.microphoneDevice.empty()
      && !rec::validMicrophone(m_config.microphoneDevice)) {
    return std::unexpected("Choose a valid microphone for screen recording");
  }
  m_status.mode = mode;
  m_copyToClipboard = m_config.copyToClipboard;
  if (mode == Mode::Replay) {
    m_status.replayDuration = std::chrono::seconds(m_config.replayDuration);
  }
  updateStatusLocked(State::Starting);
  m_status.backend = Backend::Unknown;
  m_status.error.clear();
  // Snapshot on the main thread. A config reload during source selection
  // must only affect the next recording.
  m_worker = std::jthread([this, config = m_config, mode](const std::stop_token& shutdown) {
    auto outcome = record(shutdown, config, mode);
    if (!shutdown.stop_requested() && (!outcome || !outcome->empty())) {
      report(outcome);
    }
    std::scoped_lock finishLock(m_mutex);
    m_status.error.clear();
    if (!outcome) {
      m_status.error = outcome.error();
    } else if (!outcome->empty()) {
      m_status.lastFile = *outcome;
    }
    updateStatusLocked(State::Idle);
    m_pauseRequest.reset();
  });
  return {};
}

RecorderService::Result RecorderService::stop(Mode mode) {
  std::scoped_lock lock(m_mutex);
  if (m_status.state == State::Idle || m_status.state == State::Stopping || m_status.mode != mode) {
    return std::unexpected(mode == Mode::Replay ? "Instant Replay is not running" : "No screen recording to stop");
  }
  updateStatusLocked(State::Stopping);
  return {};
}

RecorderService::Result RecorderService::toggle(Mode mode) {
  const auto current = status();
  return current.state == State::Idle || current.mode != mode ? start(mode) : stop(mode);
}

RecorderService::Result RecorderService::saveReplay() {
  std::scoped_lock lock(m_mutex);
  if (m_status.state != State::Replaying) {
    return std::unexpected("Instant Replay is not ready");
  }
  if (m_status.savingReplay) {
    return std::unexpected("A replay is already being saved");
  }
  m_status.savingReplay = true;
  if (m_onChange) {
    DeferredCall::callLater(m_onChange);
  }
  return {};
}

void RecorderService::finishReplaySave(const Outcome& outcome) {
  {
    std::scoped_lock lock(m_mutex);
    m_status.savingReplay = false;
    if (outcome) {
      m_status.lastFile = *outcome;
      m_status.error.clear();
    } else {
      m_status.error = outcome.error();
    }
    if (m_onChange) {
      DeferredCall::callLater(m_onChange);
    }
  }
  report(outcome);
}

RecorderService::Result RecorderService::togglePause() { return setPaused(status().state != State::Paused); }

RecorderService::Result RecorderService::setPaused(bool paused) {
  std::scoped_lock lock(m_mutex);
  if (m_status.state != State::Recording && m_status.state != State::Paused) {
    return std::unexpected("No screen recording to pause or resume");
  }
  // GSR 5 only has a toggle. Repeated pause requests must send SIGUSR2
  // just once, including while a command is in flight (test_signals).
  if (m_pauseRequest && *m_pauseRequest != paused) {
    return std::unexpected("A pause or resume request is pending");
  }
  if (paused != (m_status.state == State::Paused)) {
    m_pauseRequest = paused;
  }
  return {};
}

RecorderService::Outcome
RecorderService::record(const std::stop_token& shutdown, const RecordingConfig& config, Mode mode) {
  auto backend = probe();
  if (!backend) {
    return std::unexpected(backend.error());
  }
  ControlSocket socket;
  if (*backend == Backend::Ipc && !socket.prepare()) {
    return std::unexpected("Cannot create a private recorder socket in the runtime directory");
  }
  {
    std::scoped_lock lock(m_mutex);
    m_status.backend = *backend;
    if (m_status.state == State::Stopping || shutdown.stop_requested()) {
      return std::string{};
    }
  }
  const auto container = enumToKey(rec::containers, config.container);
  const bool replay = mode == Mode::Replay;
  recording::Output output;
  if (auto result = output.prepare(config, container, mode); !result) {
    return std::unexpected(result.error());
  }
  auto args = recordingArguments(config, container, output.path(), replay);
  if (*backend == Backend::Ipc) {
    args.insert(args.end(), {"-ipc", socket.path});
  }

  bool ready = false;
  bool forced = false;
  std::optional<Clock::time_point> deadline;
  std::optional<Clock::time_point> saveDeadline;
  process::RunCallbacks callbacks;
  process::LineBuffer progress, paths;
  if (replay) {
    // Replay creates no output until the first save. Both GSR versions emit
    // FPS updates only after the portal picker closes (test_replay_picker).
    callbacks.stdErr = [&](std::string_view chunk) {
      if (!ready) {
        progress.append(chunk, [&](const std::string& line) {
          if (line.contains("update fps:")) {
            ready = true;
          }
        });
      }
    };
    if (*backend == Backend::Signals) {
      // SIGUSR1 requests a clip. Only the path on stdout confirms completion.
      callbacks.stdOut = [&](std::string_view chunk) {
        paths.append(chunk, [&](const std::string& line) {
          if (saveDeadline && line.starts_with('/')) {
            saveDeadline.reset();
            finishReplaySave(output.publishReplay(line));
          }
        });
      };
    }
  }

  process::RunOptions options;
  options.maxOutputBytes = 8192;
  options.onRunning = [&](pid_t pid) {
    if (deadline) {
      if (!forced && Clock::now() >= *deadline) {
        forced = true;
        ::kill(pid, SIGKILL);
      }
      return;
    }
    if (!ready && !replay) {
      ready = output.started();
    }
    if (saveDeadline) {
      if (Clock::now() < *saveDeadline) {
        return;
      }
      saveDeadline.reset();
      finishReplaySave(std::unexpected("GPU Screen Recorder did not confirm the replay in time"));
    }
    bool save = false;
    bool stopping = false;
    std::optional<bool> pause;
    {
      std::scoped_lock lock(m_mutex);
      stopping = shutdown.stop_requested() || m_status.state == State::Stopping;
      if (!stopping && ready && m_status.state != State::Paused) {
        updateStatusLocked(replay ? State::Replaying : State::Recording);
      }
      pause = m_pauseRequest;
      save = m_status.savingReplay;
    }
    // A stop immediately following a save must let that clip finish first.
    if (save) {
      if (*backend == Backend::Ipc) {
        const auto reply =
            socket.send({{"id", 1}, {"name", "save-replay"}, {"data", {{"seconds", config.replayDuration}}}}, 8s);
        if (reply && reply->contains("data") && reply->at("data").is_string()) {
          finishReplaySave(output.publishReplay(reply->at("data").get_ref<const std::string&>()));
        } else {
          finishReplaySave(std::unexpected("GPU Screen Recorder could not save the replay"));
        }
      } else if (::kill(pid, SIGUSR1) == 0) {
        saveDeadline = Clock::now() + 8s;
      } else {
        finishReplaySave(std::unexpected("Could not request a replay from GPU Screen Recorder"));
      }
    } else if (stopping) {
      deadline = Clock::now() + (ready ? 8s : 2s);
      // A broken control socket must not leave the desktop recording after
      // stop or shutdown. SIGINT also asks GSR 6 to finalize the output.
      const auto reply =
          ready && *backend == Backend::Ipc ? socket.send({{"id", 1}, {"name", "stop"}}, 5s) : std::nullopt;
      if (!reply || (!replay && (!reply->contains("data") || reply->at("data") != output.path()))) {
        ::kill(pid, SIGINT);
      }
    } else if (pause) {
      const bool ok = *backend == Backend::Ipc
          ? socket.send({{"id", 1}, {"name", "set-paused"}, {"data", *pause}}, 1s).has_value()
          : ::kill(pid, SIGUSR2) == 0;
      std::unique_lock lock(m_mutex);
      m_pauseRequest.reset();
      if (m_status.state == State::Stopping) {
        return;
      }
      if (!ok) {
        constexpr auto kError = "Could not change the pause state of gpu-screen-recorder";
        m_status.error = kError;
        lock.unlock();
        report(std::unexpected(kError));
        return;
      }
      m_status.error.clear();
      updateStatusLocked(*pause ? State::Paused : State::Recording);
    }
  };

  const auto result = process::runSync(args, options, callbacks);
  const bool saved = output.saved();
  // Both releases use exit 60 for cancellation in the portal picker.
  if (!ready && !saved && (result.exitCode == 60 || deadline)) {
    return std::string{};
  }
  if (replay && result && !forced && !saveDeadline) {
    if (!deadline) {
      return std::unexpected("Instant Replay stopped unexpectedly");
    }
    return std::string{};
  }
  if (forced || !result || !saved) {
    kLog.warn("Recorder exited with code {}: {}", result.exitCode, result.err);
    if (forced) {
      return std::unexpected("GPU Screen Recorder did not finish saving in time");
    }
    if (replay && saveDeadline) {
      return std::unexpected("GPU Screen Recorder stopped before confirming the replay");
    }
    if (result.exitCode == 0) {
      return std::unexpected("GPU Screen Recorder exited without writing a video");
    }
    if (result.exitCode == 50) {
      return std::unexpected("GPU Screen Recorder could not find the selected audio source");
    }
    if (result.exitCode == 54) {
      return std::unexpected(
          "GPU Screen Recorder could not use the selected codec. Check your video driver and encoder support."
      );
    }
    return std::unexpected(
        std::format("gpu-screen-recorder could not save the recording (exit code {})", result.exitCode)
    );
  }
  return output.path();
}
