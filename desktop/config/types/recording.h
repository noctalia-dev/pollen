#pragma once

#include "pollen-desktop-ipc/recording.h"

#include <cstdint>
#include <string>

namespace pollen::desktop {
  struct RecordingConfig {
    std::string directory;
    std::string filenamePattern;
    std::string replayFilenamePattern;
    bool copyToClipboard = false;
    ipc::recording::Container container = ipc::recording::Container::Mp4;
    std::int32_t frameRate = ipc::recording::defaultFrameRate;
    ipc::recording::FrameRateMode frameRateMode = ipc::recording::FrameRateMode::Variable;
    ipc::recording::VideoCodec videoCodec = ipc::recording::VideoCodec::H264;
    ipc::recording::Encoder encoder = ipc::recording::Encoder::Gpu;
    ipc::recording::Quality quality = ipc::recording::Quality::VeryHigh;
    bool showCursor = true;
    bool recordDesktopAudio = true;
    bool recordMicrophone = false;
    std::string microphoneDevice;
    ipc::recording::AudioCodec audioCodec = ipc::recording::AudioCodec::Opus;
    std::int32_t audioBitrate = 0;
    std::int32_t replayDuration = ipc::recording::defaultReplayDuration;

    bool operator==(const RecordingConfig&) const = default;
  };
} // namespace pollen::desktop
