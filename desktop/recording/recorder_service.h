#pragma once

#include "config/types/recording.h"

#include <chrono>
#include <expected>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

class IpcService;

class RecorderService {
public:
  enum class Mode { Recording, Replay };
  enum class State { Idle, Starting, Recording, Paused, Replaying, Stopping };
  enum class Backend { Unknown, Signals, Ipc };
  struct Status {
    State state = State::Idle;
    Mode mode = Mode::Recording;
    Backend backend = Backend::Unknown;
    std::chrono::seconds elapsed{};
    std::chrono::seconds replayDuration{};
    bool savingReplay = false;
    std::string lastFile;
    std::string error;
  };

  using Result = std::expected<void, std::string>;
  using Outcome = std::expected<std::string, std::string>;
  using Feedback = std::function<void(Mode, const Outcome&, bool copyToClipboard)>;

  explicit RecorderService(const pollen::desktop::RecordingConfig& config) : m_config(config) {}
  RecorderService(pollen::desktop::RecordingConfig&&) = delete;
  static bool available();
  Status status() const;
  Result start(Mode mode = Mode::Recording);
  Result stop(Mode mode = Mode::Recording);
  Result toggle(Mode mode = Mode::Recording);
  Result saveReplay();
  Result setPaused(bool paused);
  Result togglePause();
  void registerIpc(IpcService& ipc);
  void setFeedback(Feedback feedback);
  void setChangeCallback(std::function<void()> callback);

private:
  using Clock = std::chrono::steady_clock;

  Outcome record(const std::stop_token& shutdown, const pollen::desktop::RecordingConfig& config, Mode mode);
  void finishReplaySave(const Outcome& outcome);
  void report(Outcome outcome);
  void updateStatusLocked(State state);

  const pollen::desktop::RecordingConfig& m_config;
  mutable std::mutex m_mutex;
  Status m_status;
  Clock::time_point m_since;
  Clock::duration m_elapsed{};
  std::optional<bool> m_pauseRequest;
  Feedback m_feedback;
  bool m_copyToClipboard = false;
  std::function<void()> m_onChange;
  // Destroyed first so shutdown can finalize the file before releasing the state.
  std::jthread m_worker;
};
