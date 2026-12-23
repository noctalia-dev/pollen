#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

struct pw_stream;
struct pw_thread_loop;

namespace pollen {
  // A single short-lived PipeWire stream. Only the peak and stream state cross to the UI thread.
  class AudioTest {
  public:
    enum class Kind { Microphone, Left, Right, Mono };
    enum class State { Connecting, Running, Finished, Failed };

    AudioTest(Kind kind, std::uint64_t serial);
    ~AudioTest();
    AudioTest(const AudioTest&) = delete;
    AudioTest& operator=(const AudioTest&) = delete;

    Kind kind() const { return m_kind; }
    std::uint64_t serial() const { return m_serial; }
    State state() const;
    float takePeak() { return m_peak.exchange(0.F); }

  private:
    bool connect();
    void process();

    const Kind m_kind;
    const std::uint64_t m_serial;
    const std::chrono::steady_clock::time_point m_start = std::chrono::steady_clock::now();
    pw_thread_loop* m_loop = nullptr;
    pw_stream* m_stream = nullptr;
    bool m_started = false;
    std::atomic<State> m_state{State::Connecting};
    std::atomic<float> m_peak{0.F};
    std::uint32_t m_frame = 0;
    bool m_draining = false;
  };
} // namespace pollen
