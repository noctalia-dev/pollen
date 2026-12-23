#pragma once

#include "pollen-desktop-ipc/enum_option.h"

#include <cstdint>
#include <string_view>

namespace pollen::desktop::ipc::recording {
  inline constexpr auto page = "screen-recording";
  inline constexpr auto widgetType = "screen_recorder";
  inline constexpr auto widgetIcon = "video";
  inline constexpr auto replayWidgetType = "instant_replay";
  inline constexpr auto replayIcon = "history";
  inline constexpr auto replayStopIcon = "player-stop-filled";
  inline constexpr auto hideInactive = "hide_inactive";
  inline constexpr auto section = "recording";
  inline constexpr auto directory = "directory";
  inline constexpr auto filenamePattern = "filename_pattern";
  inline constexpr auto replayFilenamePattern = "replay_filename_pattern";
  inline constexpr auto copyToClipboard = "copy_to_clipboard";
  inline constexpr auto container = "container";
  inline constexpr auto frameRate = "frame_rate";
  inline constexpr auto frameRateMode = "frame_rate_mode";
  inline constexpr auto videoCodec = "video_codec";
  inline constexpr auto encoder = "encoder";
  inline constexpr auto quality = "quality";
  inline constexpr auto showCursor = "show_cursor";
  inline constexpr auto recordDesktopAudio = "record_desktop_audio";
  inline constexpr auto recordMicrophone = "record_microphone";
  inline constexpr auto microphoneDevice = "microphone_device";
  inline constexpr auto audioCodec = "audio_codec";
  inline constexpr auto audioBitrate = "audio_bitrate";
  inline constexpr auto replayDuration = "replay_duration";

  inline constexpr int minFrameRate = 1;
  inline constexpr int maxFrameRate = 240;
  inline constexpr int defaultFrameRate = 60;
  inline constexpr int maxAudioBitrate = 512;
  inline constexpr int minReplayDuration = 5;
  inline constexpr int maxReplayDuration = 3600;
  inline constexpr int defaultReplayDuration = 30;

  enum class Container : std::uint8_t { Mp4, Mkv };
  inline constexpr EnumOption<Container> mp4{Container::Mp4, "mp4", "settings.options.mp4"};
  inline constexpr EnumOption<Container> containers[] = {
      mp4,
      {Container::Mkv, "mkv", "settings.options.mkv"},
  };

  enum class FrameRateMode : std::uint8_t { Variable, Constant, Content };
  inline constexpr EnumOption<FrameRateMode> frameRateModes[] = {
      {FrameRateMode::Variable, "vfr", "settings.options.recording-variable"},
      {FrameRateMode::Constant, "cfr", "settings.options.recording-constant"},
      {FrameRateMode::Content, "content", "settings.options.recording-content"},
  };

  enum class VideoCodec : std::uint8_t { H264, Hevc, Av1, Vp8, Vp9 };
  inline constexpr EnumOption<VideoCodec> vp8{VideoCodec::Vp8, "vp8", "settings.options.vp8"};
  inline constexpr EnumOption<VideoCodec> videoCodecs[] = {
      {VideoCodec::H264, "h264", "settings.options.h264"}, {VideoCodec::Hevc, "hevc", "settings.options.hevc"},
      {VideoCodec::Av1, "av1", "settings.options.av1"},    vp8,
      {VideoCodec::Vp9, "vp9", "settings.options.vp9"},
  };

  // Keep the user's VP8 preference for MKV. FFmpeg cannot mux VP8 into MP4.
  constexpr bool supportsVideoCodec(std::string_view format, std::string_view codec) {
    return format != mp4.key || codec != vp8.key;
  }

  enum class Encoder : std::uint8_t { Gpu, Cpu };
  inline constexpr EnumOption<Encoder> encoders[] = {
      {Encoder::Gpu, "gpu", "settings.options.recording-gpu"},
      {Encoder::Cpu, "cpu", "settings.options.recording-cpu"},
  };

  enum class Quality : std::uint8_t { Medium, High, VeryHigh, Ultra };
  inline constexpr EnumOption<Quality> qualities[] = {
      {Quality::Medium, "medium", "settings.options.medium"},
      {Quality::High, "high", "settings.options.high"},
      {Quality::VeryHigh, "very_high", "settings.options.very-high"},
      {Quality::Ultra, "ultra", "settings.options.ultra"},
  };

  // GSR splits a single track on '|'. A device name must identify just one input.
  constexpr bool validMicrophone(std::string_view name) {
    return !name.empty() && !name.contains('|') && !name.contains('\0');
  }

  enum class AudioCodec : std::uint8_t { Opus, Aac };
  inline constexpr EnumOption<AudioCodec> audioCodecs[] = {
      {AudioCodec::Opus, "opus", "settings.options.opus"},
      {AudioCodec::Aac, "aac", "settings.options.aac"},
  };
} // namespace pollen::desktop::ipc::recording
