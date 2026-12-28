#include "pipewire/privacy_capture_classification.h"
#include "test_check.h"

namespace {

  using pollen::desktop::pipewire::classifyPrivacyCapture;

  PipeWireNodeData node(std::string mediaClass, std::string name = {}) {
    PipeWireNodeData nd;
    nd.mediaClass = std::move(mediaClass);
    nd.name = std::move(name);
    return nd;
  }

  void testCaptureKinds() {
    const auto mic = node("Audio/Source", "alsa_input.usb");
    auto recorder = node("Stream/Input/Audio", "obs");
    TEST_CHECK(!classifyPrivacyCapture(mic, recorder).has_value());
    recorder.running = true;
    TEST_CHECK(classifyPrivacyCapture(mic, recorder) == PrivacyCaptureKind::Microphone);

    // A loopback or filter capture stream is plumbing, not an application listening.
    auto loopback = recorder;
    loopback.linkGroup = "loopback-1";
    TEST_CHECK(!classifyPrivacyCapture(mic, loopback).has_value());

    const auto viewer = node("Stream/Input/Video", "firefox");
    TEST_CHECK(classifyPrivacyCapture(node("Video/Source", "xdpw-stream-42"), viewer) == PrivacyCaptureKind::Screen);
    TEST_CHECK(
        classifyPrivacyCapture(node("Video/Source", "v4l2_input.usb-cam"), viewer) == PrivacyCaptureKind::Camera
    );
    TEST_CHECK(!classifyPrivacyCapture(node("Audio/Sink"), viewer).has_value());
  }

  void testAppName() {
    auto nd = node("Stream/Input/Audio", "node-name");
    nd.description = "Description";
    TEST_CHECK(pollen::desktop::pipewire::privacyAppName(nd) == "Description");
    nd.applicationName = "Discord";
    TEST_CHECK(pollen::desktop::pipewire::privacyAppName(nd) == "Discord");
  }

} // namespace

int main() {
  testCaptureKinds();
  testAppName();
  return 0;
}
