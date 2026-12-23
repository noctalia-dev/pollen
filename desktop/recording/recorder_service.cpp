#include "recording/recorder_service.h"

#include "config/types/enum_option.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "ipc/exchange.h"
#include "system/process/process.h"
#include "time/time_format.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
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

  std::expected<std::string, std::string> reserveOutput(fs::path directory, std::string_view container) {
    if (directory.empty()) {
      const char* videos = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);
      directory = (videos ? fs::path(videos) : fs::path(g_get_home_dir()) / "Videos") / "Recordings";
    }
    if (!directory.is_absolute() || directory.native().contains('\0')) {
      return std::unexpected("Choose an absolute path for the recording folder");
    }
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
      return std::unexpected("Cannot create the recording folder: " + ec.message());
    }
    const auto filename = std::format("{}.{}", formatLocalTime("Recording %Y-%m-%d %H-%M-%S XXXXXX"), container);
    auto name = (directory / filename).string();
    const int fd = ::mkostemps(name.data(), static_cast<int>(container.size() + 1), O_CLOEXEC);
    if (fd < 0) {
      return std::unexpected("Cannot create a file in the recording folder");
    }
    ::close(fd);
    return name;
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
  recordingArguments(const RecordingConfig& config, std::string_view container, const std::string& file) {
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

    bool send(const json& request, std::chrono::milliseconds timeout, const std::string& expectedFile = {}) const {
      auto reply = pollen::ipc::exchange(
          "gpu-screen-recorder", path, request.dump() + '\n', std::chrono::steady_clock::now() + timeout, true
      );
      if (!reply) {
        kLog.warn("{}", reply.error());
        return false;
      }
      const auto response = json::parse(*reply, nullptr, false);
      return response.is_object()
          && response.contains("id")
          && response["id"] == request["id"]
          && response.contains("result")
          && response["result"] == "ok"
          && (expectedFile.empty() || (response.contains("data") && response["data"] == expectedFile));
    }
  };

  bool hasData(const std::string& file) {
    std::error_code ec;
    return fs::file_size(file, ec) > 0 && !ec;
  }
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
  if (m_status.state == State::Recording) {
    m_elapsed += now - m_since;
  }
  m_since = now;
  if (state == State::Idle) {
    m_elapsed = {};
  }
  const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(m_elapsed);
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
    DeferredCall::callLater([callback = m_feedback, outcome = std::move(outcome)] { callback(outcome); });
  }
}

RecorderService::Result RecorderService::start() {
  std::scoped_lock lock(m_mutex);
  if (m_status.state != State::Idle) {
    return std::unexpected("A screen recording is already active");
  }
  if (!available()) {
    return std::unexpected("Install gpu-screen-recorder to record the screen");
  }
  if (m_config.recordMicrophone
      && !m_config.microphoneDevice.empty()
      && !rec::validMicrophone(m_config.microphoneDevice)) {
    return std::unexpected("Choose a valid microphone for screen recording");
  }
  updateStatusLocked(State::Starting);
  m_status.backend = Backend::Unknown;
  m_status.error.clear();
  // Snapshot on the main thread. A config reload during source selection
  // must only affect the next recording.
  m_worker = std::jthread([this, config = m_config](const std::stop_token& shutdown) {
    auto outcome = record(shutdown, config);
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

RecorderService::Result RecorderService::stop() {
  std::scoped_lock lock(m_mutex);
  if (m_status.state == State::Idle || m_status.state == State::Stopping) {
    return std::unexpected("No screen recording to stop");
  }
  updateStatusLocked(State::Stopping);
  return {};
}

RecorderService::Result RecorderService::toggle() { return status().state == State::Idle ? start() : stop(); }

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

RecorderService::Outcome RecorderService::record(const std::stop_token& shutdown, const RecordingConfig& config) {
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
  auto file = reserveOutput(config.directory, container);
  if (!file) {
    return std::unexpected(file.error());
  }
  auto args = recordingArguments(config, container, *file);
  if (*backend == Backend::Ipc) {
    args.insert(args.end(), {"-ipc", socket.path});
  }

  std::error_code stampError;
  const auto reservedAt = fs::last_write_time(*file, stampError);
  bool ready = false;
  bool forced = false;
  std::optional<Clock::time_point> deadline;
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
    // GSR listens before the picker closes and truncates the reserved file
    // after source selection. A quiet recording can buffer every byte until stop
    // (desktop-recorder, test_buffered_output).
    if (!ready) {
      std::error_code ec;
      const auto modified = fs::last_write_time(*file, ec);
      ready = (!stampError && !ec && modified != reservedAt) || hasData(*file);
    }
    bool stopping = false;
    std::optional<bool> pause;
    {
      std::scoped_lock lock(m_mutex);
      stopping = shutdown.stop_requested() || m_status.state == State::Stopping;
      if (!stopping && ready && m_status.state != State::Paused) {
        updateStatusLocked(State::Recording);
      }
      pause = m_pauseRequest;
    }
    if (stopping) {
      deadline = Clock::now() + (ready ? 8s : 2s);
      // A broken control socket must not leave the desktop recording after
      // stop or shutdown. SIGINT also asks GSR 6 to finalize the output.
      if (!ready || *backend == Backend::Signals || !socket.send({{"id", 1}, {"name", "stop"}}, 5s, *file)) {
        ::kill(pid, SIGINT);
      }
    } else if (pause) {
      const bool ok = *backend == Backend::Ipc ? socket.send({{"id", 1}, {"name", "set-paused"}, {"data", *pause}}, 1s)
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

  const auto result = process::runSync(args, options);
  const bool saved = hasData(*file);
  if (!saved) {
    ::unlink(file->c_str());
    // Both releases use exit 60 for cancellation in the portal picker.
    if (!ready && (result.exitCode == 60 || deadline)) {
      return std::string{};
    }
  }
  if (forced || !result || !saved) {
    kLog.warn("Recorder exited with code {}: {}", result.exitCode, result.err);
    if (forced) {
      return std::unexpected("GPU Screen Recorder did not finish saving in time");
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
  return *file;
}
