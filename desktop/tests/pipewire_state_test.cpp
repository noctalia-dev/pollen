#include "pipewire/audio_devices.h"
#include "pipewire/pipewire_props.h"
#include "pipewire/pipewire_state.h"
#include "pollen-desktop-ipc/audio_json.h"
#include "test_check.h"

#include <array>
#include <initializer_list>
#include <spa/param/audio/raw.h>
#include <spa/param/props.h>
#include <spa/pod/builder.h>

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

  void testStereoLevels() {
    const auto left = StereoLevels::fromBalance(0.8F, -0.5F);
    TEST_NEAR(left.left, 0.8F, 0.0001F);
    TEST_NEAR(left.right, 0.4F, 0.0001F);
    const auto right = StereoLevels::fromBalance(1.25F, 1.F);
    TEST_CHECK(right.left == 0.F && right.right == 1.25F);
    TEST_NEAR(right.volume(), 1.25F, 0.0001F);
    TEST_NEAR(right.balance(), 1.F, 0.0001F);
    TEST_CHECK(StereoLevels::fromBalance(0.F, -1.F).balance() == 0.F);
    for (const float balance : {-1.F, -0.75F, 0.F, 0.25F, 1.F}) {
      const auto levels = StereoLevels::fromBalance(0.75F, balance);
      TEST_NEAR(levels.balance(), balance, 0.0001F);
      TEST_NEAR(levels.volume(), 0.75F, 0.0001F);
      TEST_NEAR(StereoLevels::fromBalance(0.3F, levels.balance()).balance(), balance, 0.0001F);
    }
  }

  void testSpeakerMap() {
    PipeWireNodeData output{.mediaClass = "Audio/Sink"};
    auto map = [&](std::initializer_list<std::uint32_t> positions) {
      std::array<std::uint8_t, 256> data{};
      spa_pod_builder builder{.data = data.data(), .size = data.size()};
      spa_pod_frame frame;
      spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
      spa_pod_builder_prop(&builder, SPA_PROP_channelMap, 0);
      spa_pod_builder_array(
          &builder, sizeof(std::uint32_t), SPA_TYPE_Id, static_cast<std::uint32_t>(positions.size()), positions.begin()
      );
      const auto* props = static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame));
      TEST_CHECK(pipewire_props::applySpeakerMap(output, props));
    };
    TEST_CHECK(pipewire_props::applyMixerLevels(output, {.volume = 0.3F, .stereo = StereoLevels{0.3F, 0.6F}}));
    map({SPA_AUDIO_CHANNEL_MONO});
    TEST_CHECK(output.channelCount == 1 && !output.balance);
    map({SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR});
    TEST_NEAR(output.balance, 0.5F, 0.0001F);
    TEST_NEAR(output.volume, 0.6F, 0.0001F);
    TEST_CHECK(pipewire_props::applyMixerLevels(output, {.stereo = StereoLevels{0.F, 0.F}}));
    TEST_NEAR(output.balance, 0.5F, 0.0001F);
    TEST_CHECK(pipewire_props::applyMixerLevels(output, {.volume = 0.3F, .stereo = StereoLevels{0.3F, 0.6F}}));
    map(
        {SPA_AUDIO_CHANNEL_FL, SPA_AUDIO_CHANNEL_FR, SPA_AUDIO_CHANNEL_FC, SPA_AUDIO_CHANNEL_LFE, SPA_AUDIO_CHANNEL_RL,
         SPA_AUDIO_CHANNEL_RR}
    );
    TEST_CHECK(output.channelCount == 6 && !output.balance);
    TEST_NEAR(output.volume, 0.3F, 0.0001F);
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

    request = encode(audio::Balance{-100});
    TEST_CHECK(!audio::parseRequest(request, 100));
    request["input"] = false;
    for (int value : {-100, 0, 100}) {
      request["balance"] = value;
      const auto decoded = audio::parseRequest(request, 100);
      TEST_CHECK(decoded && std::get<audio::Balance>(decoded->change).percent == value);
    }
    for (const auto& invalid : json::array({-101, 101, 0.5, false, "10", 18446744073709551615ULL})) {
      request["balance"] = invalid;
      TEST_CHECK(!audio::parseRequest(request, 150));
    }
    request["balance"] = 0;
    request["volume"] = 50;
    TEST_CHECK(!audio::parseRequest(request, 100));
  }

} // namespace

int main() {
  testDefaultsProgramOutputsAndCaptures();
  testAudioDeviceChanges();
  testStereoLevels();
  testSpeakerMap();
  testAudioRequests();
  return 0;
}
