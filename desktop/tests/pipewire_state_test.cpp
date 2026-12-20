#include "pipewire/pipewire_state.h"
#include "test_check.h"

namespace {

  std::unique_ptr<PipeWireNodeData> node(std::uint32_t id, std::string mediaClass, std::string name) {
    auto nd = std::make_unique<PipeWireNodeData>();
    nd->id = id;
    nd->serial = id + 100;
    nd->mediaClass = std::move(mediaClass);
    nd->name = std::move(name);
    nd->streamClassificationReady = true;
    return nd;
  }

  void testDefaultsProgramOutputsAndCaptures() {
    pipewire_state::NodeMap nodes;
    nodes[1] = node(1, "Audio/Sink", "speakers");
    nodes[2] = node(2, "Audio/Sink", "headphones");
    nodes[3] = node(3, "Audio/Source", "mic");
    nodes[4] = node(4, "Stream/Output/Audio", "firefox");
    nodes[4]->applicationName = "Firefox";
    nodes[5] = node(5, "Stream/Input/Audio", "recorder");
    nodes[5]->applicationName = "Recorder";
    nodes[6] = node(6, "Stream/Output/Audio", "loopback");
    nodes[6]->linkGroup = "loopback-1"; // filter plumbing, not a program

    const std::unordered_map<std::uint32_t, PipeWireDeviceData> devices;
    const std::unordered_map<std::uint32_t, PipeWireLinkData> links = {
        {10, {.id = 10, .outputNodeId = 3, .inputNodeId = 5}}
    };
    // Firefox pinned to the headphones by object serial.
    const std::unordered_map<std::uint32_t, std::string> targets = {{4, "102"}};
    const std::string defaultSink = "headphones";
    const std::string defaultSource = "mic";
    const std::vector<std::string> none;

    AudioState audio;
    PrivacyState privacy;
    pipewire_state::buildState(
        {
            .nodes = nodes,
            .devices = devices,
            .links = links,
            .metadataTargetObjects = targets,
            .defaultSinkName = defaultSink,
            .defaultSourceName = defaultSource,
            .applicationVolumeSinks = none,
            .cameraApps = none,
        },
        audio, privacy
    );

    TEST_CHECK(audio.sinks.size() == 2 && audio.sinks[0].id == 1);
    TEST_CHECK(audio.defaultSinkId == 2 && audio.defaultSourceId == 3);
    TEST_CHECK(audio.programOutputs.size() == 1);
    TEST_CHECK(audio.programOutputs[0].id == 4);
    TEST_CHECK(audio.programOutputs[0].routePinned && audio.programOutputs[0].routeSinkId == 2);
    TEST_CHECK(privacy.captures.size() == 1);
    TEST_CHECK(privacy.captures[0].kind == PrivacyCaptureKind::Microphone);
    TEST_CHECK(privacy.captures[0].appName == "Recorder");

    TEST_CHECK(pipewire_state::resolveTargetSink(nodes, "speakers", pipewire_state::NumericTarget::NodeId) == 1);
    TEST_CHECK(pipewire_state::resolveTargetSink(nodes, "2", pipewire_state::NumericTarget::NodeId) == 2);
    TEST_CHECK(pipewire_state::resolveTargetSink(nodes, "missing", pipewire_state::NumericTarget::NodeId) == 0);
  }

} // namespace

int main() {
  testDefaultsProgramOutputsAndCaptures();
  return 0;
}
