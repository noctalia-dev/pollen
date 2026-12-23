#pragma once

#include "core/poll_source.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>

class PipeWireSpectrum;

namespace compositors::umbriel {

  class UmbrielRuntime;

  // Streams the audio spectrum to Umbriel's effects, and listens to the spectrum only while enabled.
  class UmbrielAudioProvider final : public PollSource {
  public:
    UmbrielAudioProvider(UmbrielRuntime& runtime, PipeWireSpectrum& spectrum);
    ~UmbrielAudioProvider() override;
    UmbrielAudioProvider(const UmbrielAudioProvider&) = delete;
    UmbrielAudioProvider& operator=(const UmbrielAudioProvider&) = delete;

    void setEnabled(bool enabled);
    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  protected:
    void doAddPollFds(std::vector<pollfd>& fds) override;

  private:
    using Clock = std::chrono::steady_clock;
    using Bands = std::array<float, 64>;
    void onSpectrumChanged();
    Bands snapshot() const;
    void disconnect();
    bool connectSocket();
    bool readReply();
    bool writeSnapshot();

    UmbrielRuntime& m_runtime;
    PipeWireSpectrum& m_spectrum;
    std::uint64_t m_spectrumListener = 0;
    bool m_enabled = false;
    bool m_dirty = true;
    bool m_awaitingReply = false;
    int m_fd = -1;
    std::string m_output;
    std::size_t m_written = 0;
    std::string m_input;
    Clock::time_point m_due;
    Clock::time_point m_lastSentAt;
    std::chrono::milliseconds m_backoff{100};
  };

} // namespace compositors::umbriel
