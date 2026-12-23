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
  enum class State { Idle, Starting, Recording, Paused, Stopping };
  enum class Backend { Unknown, Signals, Ipc };
  struct Status {
    State state = State::Idle;
    Backend backend = Backend::Unknown;
    std::chrono::seconds elapsed{};
    std::string lastFile;
    std::string error;
  };

  using Result = std::expected<void, std::string>;
  using Outcome = std::expected<std::string, std::string>;
  using Feedback = std::function<void(const Outcome&)>;

  explicit RecorderService(const pollen::desktop::RecordingConfig& config) : m_config(config) {}
  RecorderService(pollen::desktop::RecordingConfig&&) = delete;
  static bool available();
  Status status() const;
  Result start();
  Result stop();
  Result toggle();
  Result setPaused(bool paused);
  Result togglePause();
  void registerIpc(IpcService& ipc);
  void setFeedback(Feedback feedback);
  void setChangeCallback(std::function<void()> callback);

private:
  using Clock = std::chrono::steady_clock;

  Outcome record(const std::stop_token& shutdown, const pollen::desktop::RecordingConfig& config);
  void report(Outcome outcome);
  void updateStatusLocked(State state);

  const pollen::desktop::RecordingConfig& m_config;
  mutable std::mutex m_mutex;
  Status m_status;
  Clock::time_point m_since;
  Clock::duration m_elapsed{};
  std::optional<bool> m_pauseRequest;
  Feedback m_feedback;
  std::function<void()> m_onChange;
  // Destroyed first so shutdown can finalize the file before releasing the state.
  std::jthread m_worker;
};
