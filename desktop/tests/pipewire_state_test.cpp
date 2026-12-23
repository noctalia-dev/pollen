#include "pipewire/audio_devices.h"
#include "pipewire/pipewire_state.h"
#include "pollen-desktop-ipc/audio_json.h"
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

  void testAudioDeviceChanges() {
    namespace audio = pollen::desktop::ipc::audio;
    AudioState state{
        .sinks =
            {{.id = 1, .name = "speakers", .description = "Speakers"},
             {.id = 2, .name = "headphones", .description = "Headphones"},
             {.id = 4, .name = "hdmi", .available = false}},
        .sources = {{.id = 3, .name = "microphone"}},
        .defaultSinkId = 1,
        .defaultSourceId = 3,
    };
    const auto devices = audioDevices(state.sinks, state.defaultSinkId);
    TEST_CHECK(devices.size() == 2 && devices[0].label == "Headphones" && devices[1].id == 1);
    TEST_CHECK(audioDevices(state.sources, state.defaultSourceId).front().label == "microphone");
    const auto unplugged = audioDevices(state.sinks, 4);
    TEST_CHECK(unplugged.size() == 3 && !unplugged.back().available);

    const audio::Request volume{false, 1, "speakers", audio::Volume{75}};
    TEST_CHECK(matchesAudioDevice(state, volume));
    TEST_CHECK(matchesAudioDevice(state, {true, 3, "microphone", audio::Mute{true}}));
    TEST_CHECK(!matchesAudioDevice(state, {false, 3, "microphone", audio::Select{}}));
    TEST_CHECK(!matchesAudioDevice(state, {false, 4, "hdmi", audio::Select{}}));
    TEST_CHECK(matchesAudioDevice(state, {false, 2, "headphones", audio::Select{}}));
    state.defaultSinkId = 2;
    TEST_CHECK(!matchesAudioDevice(state, volume));
    state.defaultSinkId = 1;
    state.sinks.front().name = "replacement";
    TEST_CHECK(!matchesAudioDevice(state, volume));
    state.sinks.clear();
    TEST_CHECK(!matchesAudioDevice(state, volume));
  }

  void testAudioRequests() {
    namespace audio = pollen::desktop::ipc::audio;
    using nlohmann::json;
    auto encode = [](audio::Change change) { return json::parse(json(audio::Request{true, 3, "mic", change}).dump()); };
    auto request = encode(audio::Volume{150});
    TEST_CHECK(!audio::parseRequest(request, 100));
    const auto volume = audio::parseRequest(request, 150);
    TEST_CHECK(volume && volume->input && volume->id == 3 && std::get<audio::Volume>(volume->change).percent == 150);
    TEST_CHECK(audio::parseRequest(encode(audio::Volume{0}), 100));
    TEST_CHECK(!audio::parseRequest(encode(audio::Volume{-1}), 100));
    TEST_CHECK(!audio::parseRequest(encode(audio::Volume{151}), 150));
    request["volume"] = 0.5;
    TEST_CHECK(!audio::parseRequest(request, 100));
    request = encode(audio::Mute{false});
    TEST_CHECK(audio::parseRequest(request, 100));
    request["mute"] = 1;
    TEST_CHECK(!audio::parseRequest(request, 100));
    request = encode(audio::Select{});
    TEST_CHECK(audio::parseRequest(request, 100));
    request["mute"] = true;
    TEST_CHECK(!audio::parseRequest(request, 100));
    request.erase("select");
    request["id"] = 4294967299ULL;
    TEST_CHECK(!audio::parseRequest(request, 100));
  }

} // namespace

int main() {
  testDefaultsProgramOutputsAndCaptures();
  testAudioDeviceChanges();
  testAudioRequests();
  return 0;
}
