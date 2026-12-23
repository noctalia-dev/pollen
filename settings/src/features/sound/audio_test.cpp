#include "features/sound/audio_test.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <string>

namespace pollen {
  namespace {
    constexpr std::uint32_t kRate = 48000;
    constexpr std::uint32_t kFrames = kRate / 2;

    float tone(std::uint32_t frame) {
      // Fade the ends of the half-second tone so neither edge clicks.
      constexpr auto fade = kRate / 50;
      const float gain = 0.12F * static_cast<float>(std::min({frame, kFrames - frame, fade})) / fade;
      return gain * std::sin(2.F * std::numbers::pi_v<float> * 440.F * static_cast<float>(frame) / kRate);
    }
  } // namespace

  AudioTest::AudioTest(Kind kind, std::uint64_t serial) : m_kind(kind), m_serial(serial) {
    pw_init(nullptr, nullptr);
    m_loop = pw_thread_loop_new("sound-test", nullptr);
    if (!m_loop || !connect() || pw_thread_loop_start(m_loop) < 0) {
      m_state = State::Failed;
      return;
    }
    m_started = true;
  }

  AudioTest::~AudioTest() {
    if (m_started) {
      pw_thread_loop_stop(m_loop);
    }
    if (m_stream) {
      pw_stream_destroy(m_stream);
    }
    if (m_loop) {
      pw_thread_loop_destroy(m_loop);
    }
    pw_deinit();
  }

  AudioTest::State AudioTest::state() const {
    using namespace std::chrono_literals;
    const auto state = m_state.load();
    if ((state == State::Connecting || (state == State::Running && m_kind != Kind::Microphone))
        && std::chrono::steady_clock::now() - m_start > 4s) {
      return State::Failed;
    }
    return state;
  }

  bool AudioTest::connect() {
    static const pw_stream_events events = [] {
      pw_stream_events e{};
      e.version = PW_VERSION_STREAM_EVENTS;
      e.state_changed = [](void* data, pw_stream_state, pw_stream_state state, const char*) {
        auto& self = *static_cast<AudioTest*>(data);
        if (state == PW_STREAM_STATE_STREAMING) {
          self.m_state = State::Running;
        } else if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
          self.m_state = State::Failed;
        }
      };
      e.process = [](void* data) { static_cast<AudioTest*>(data)->process(); };
      e.drained = [](void* data) { static_cast<AudioTest*>(data)->m_state = State::Finished; };
      return e;
    }();
    const bool input = m_kind == Kind::Microphone;
    const auto target = std::to_string(m_serial);
    // Never let an unplugged test target fall back to another microphone or speaker.
    auto* props = pw_properties_new(
        PW_KEY_APP_NAME, "Pollen Settings", PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY,
        input ? "Capture" : "Playback", PW_KEY_TARGET_OBJECT, target.c_str(), "node.dont-fallback", "true",
        "node.dont-move", "true", nullptr
    );
    if (!props) {
      return false;
    }
    const char* name = input ? "Microphone test" : "Speaker test";
    m_stream = pw_stream_new_simple(pw_thread_loop_get_loop(m_loop), name, props, &events, this);
    if (!m_stream) {
      return false;
    }
    const bool stereo = m_kind == Kind::Left || m_kind == Kind::Right;
    spa_audio_info_raw raw{.format = SPA_AUDIO_FORMAT_F32, .rate = kRate, .channels = stereo ? 2U : 1U};
    raw.position[0] = stereo ? SPA_AUDIO_CHANNEL_FL : SPA_AUDIO_CHANNEL_MONO;
    if (stereo) {
      raw.position[1] = SPA_AUDIO_CHANNEL_FR;
    }
    std::array<std::uint8_t, 512> buffer{};
    spa_pod_builder builder{.data = buffer.data(), .size = buffer.size()};
    const spa_pod* format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &raw);
    constexpr auto flags = static_cast<pw_stream_flags>(
        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_DONT_RECONNECT
    );
    return pw_stream_connect(m_stream, input ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, &format, 1)
        >= 0;
  }

  void AudioTest::process() {
    if (m_draining) {
      return;
    }
    auto* buffer = pw_stream_dequeue_buffer(m_stream);
    if (!buffer) {
      return;
    }
    auto* block = buffer->buffer;
    if (!block || block->n_datas == 0 || !block->datas[0].data || !block->datas[0].chunk) {
      pw_stream_queue_buffer(m_stream, buffer);
      return;
    }
    auto& data = block->datas[0];
    auto& chunk = *data.chunk;
    auto* samples = static_cast<float*>(data.data);
    if (m_kind == Kind::Microphone) {
      if (chunk.offset <= data.maxsize
          && chunk.offset % sizeof(float) == 0
          && (static_cast<std::uint32_t>(chunk.flags) & SPA_CHUNK_FLAG_EMPTY) == 0) {
        const auto count = std::min(chunk.size, data.maxsize - chunk.offset) / sizeof(float);
        samples += chunk.offset / sizeof(float);
        float peak = 0.F;
        for (std::size_t i = 0; i < count; ++i) {
          peak = std::max(peak, std::abs(samples[i]));
        }
        auto previous = m_peak.load();
        while (peak > previous && !m_peak.compare_exchange_weak(previous, peak)) {
          // The UI can consume the previous peak between buffers.
        }
      }
    } else {
      const auto channels = m_kind == Kind::Mono ? 1U : 2U;
      const auto stride = channels * sizeof(float);
      const auto capacity = data.maxsize / stride;
      const auto requested = buffer->requested ? buffer->requested : capacity;
      const auto frames = std::min<std::size_t>({capacity, requested, kFrames - m_frame});
      for (std::size_t i = 0; i < frames; ++i) {
        const float value = tone(m_frame++);
        *samples++ = m_kind == Kind::Right ? 0.F : value;
        if (channels == 2) {
          *samples++ = m_kind == Kind::Left ? 0.F : value;
        }
      }
      chunk.offset = 0;
      chunk.stride = static_cast<std::int32_t>(stride);
      chunk.size = static_cast<std::uint32_t>(frames * stride);
      buffer->size = frames;
    }
    pw_stream_queue_buffer(m_stream, buffer);
    if (m_frame == kFrames) {
      m_draining = true;
      if (pw_stream_flush(m_stream, true) < 0) {
        m_state = State::Failed;
      }
    }
  }
} // namespace pollen
