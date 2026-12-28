#include "pipewire/privacy_capture_classification.h"

#include "util/string_utils.h"

#include <algorithm>
#include <array>

namespace {

  constexpr auto kPrivacyAudioNodeClasses = std::to_array<std::string_view>({
      "Stream/Input/Audio",
  });

  constexpr auto kMicrophoneSourceClasses = std::to_array<std::string_view>({
      "Audio/Source",
  });

  constexpr auto kCameraSourceClasses = std::to_array<std::string_view>({
      "Video/Source",
  });

  constexpr auto kVideoCaptureConsumerClasses = std::to_array<std::string_view>({
      "Stream/Input/Video",
  });

  constexpr auto kScreenShareNamePrefixes = std::to_array<std::string_view>({
      "xdpw-stream",
      "xdph-streaming",
      "gsr-default",
      "game capture",
      "screen",
      "desktop",
      "display",
      "cast",
      "webrtc",
  });

  constexpr auto kScreenShareExactNames = std::to_array<std::string_view>({
      "gsr-default_output",
  });

  constexpr auto kScreenShareWeakNamePrefixes = std::to_array<std::string_view>({
      "v4l2",
  });

  constexpr auto kScreenShareNameFragments = std::to_array<std::string_view>({
      "screen-cast",
      "screen-capture",
      "desktop-capture",
      "monitor-capture",
      "window-capture",
      "game-capture",
  });

  bool matchesScreenShareName(std::string_view mediaName, bool includeWeakPrefixes) {
    if (mediaName.empty()) {
      return false;
    }

    const std::string lower = StringUtils::toLower(mediaName);
    return std::ranges::any_of(
               kScreenShareNamePrefixes, [&lower](std::string_view prefix) { return lower.starts_with(prefix); }
           )
        || (includeWeakPrefixes
            && std::ranges::any_of(
                kScreenShareWeakNamePrefixes, [&lower](std::string_view prefix) { return lower.starts_with(prefix); }
            ))
        || std::ranges::contains(kScreenShareExactNames, lower)
        || std::ranges::any_of(kScreenShareNameFragments, [&lower](std::string_view fragment) {
             return lower.contains(fragment);
           });
  }

  bool isMicrophoneSource(const PipeWireNodeData& nd) {
    return std::ranges::contains(kMicrophoneSourceClasses, nd.mediaClass);
  }

  bool isCameraSource(const PipeWireNodeData& nd) { return std::ranges::contains(kCameraSourceClasses, nd.mediaClass); }

  bool isVideoCaptureConsumer(const PipeWireNodeData& nd) {
    return std::ranges::contains(kVideoCaptureConsumerClasses, nd.mediaClass);
  }

  bool isScreenSource(const PipeWireNodeData& nd) {
    if (!nd.mediaClass.contains("Video") || nd.mediaClass.contains("Audio")) {
      return false;
    }

    if (matchesScreenShareName(nd.mediaName, true) || matchesScreenShareName(nd.streamTitle, false)) {
      return true;
    }

    if (isCameraSource(nd)) {
      return matchesScreenShareName(nd.name, false);
    }
    return matchesScreenShareName(nd.name, true);
  }

} // namespace

namespace pollen::desktop::pipewire {

  bool isPrivacyAudioCaptureConsumer(const PrivacyAudioConsumerProperties& properties) {
    return properties.mediaClass == "Stream/Input/Audio"
        && properties.running
        && properties.linkGroup.empty()
        && !properties.nodePassive
        && !properties.streamCaptureSink;
  }

  bool isPrivacyCandidateClass(std::string_view mediaClass) {
    return std::ranges::contains(kPrivacyAudioNodeClasses, mediaClass)
        || (mediaClass.contains("Video") && !mediaClass.contains("Audio"));
  }

  bool isAudioCaptureConsumer(const PipeWireNodeData& nd) {
    return isPrivacyAudioCaptureConsumer({
        .mediaClass = nd.mediaClass,
        .linkGroup = nd.linkGroup,
        .nodePassive = nd.nodePassive,
        .streamCaptureSink = nd.streamCaptureSink,
        .running = nd.running,
    });
  }

  std::string privacyAppName(const PipeWireNodeData& nd) {
    if (!nd.applicationName.empty()) {
      return nd.applicationName;
    }
    if (!nd.streamTitle.empty()) {
      return nd.streamTitle;
    }
    if (!nd.description.empty()) {
      return nd.description;
    }
    return nd.name;
  }

  std::optional<PrivacyCaptureKind>
  classifyPrivacyCapture(const PipeWireNodeData& source, const PipeWireNodeData& consumer) {
    if (isMicrophoneSource(source) && isAudioCaptureConsumer(consumer)) {
      return PrivacyCaptureKind::Microphone;
    }
    if (isScreenSource(source) && isVideoCaptureConsumer(consumer)) {
      return PrivacyCaptureKind::Screen;
    }
    if (isCameraSource(source) && isVideoCaptureConsumer(consumer)) {
      return PrivacyCaptureKind::Camera;
    }
    return std::nullopt;
  }

} // namespace pollen::desktop::pipewire
