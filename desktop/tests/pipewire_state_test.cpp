#include "pipewire/audio_devices.h"
#include "pipewire/pipewire_props.h"
#include "pipewire/pipewire_state.h"
#include "pollen-desktop-ipc/audio_json.h"
#include "test_check.h"

#include <array>
#include <initializer_list>
#include <pipewire/device.h>
#include <pipewire/keys.h>
#include <spa/param/audio/raw.h>
#include <spa/param/profile.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/parser.h>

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

    const pipewire_state::GraphView graph{
        .nodes = nodes,
        .devices = devices,
        .links = links,
        .metadataTargetObjects = targets,
        .defaultSinkName = defaultSink,
        .defaultSourceName = defaultSource,
        .applicationVolumeSinks = none,
        .cameraApps = none,
    };

    // The link stays in place while the client probes formats or pauses recording.
    AudioState pausedAudio;
    PrivacyState pausedPrivacy;
    pipewire_state::buildState(graph, pausedAudio, pausedPrivacy);
    TEST_CHECK(pausedPrivacy.captures.empty());

    nodes[5]->running = true;
    AudioState audio;
    PrivacyState privacy;
    pipewire_state::buildState(graph, audio, privacy);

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

    const audio::Request balance{false, 1, "speakers", audio::Balance{25}};
    TEST_CHECK(matchesAudioDevice(state, balance));
    TEST_CHECK(matchesAudioDevice(state, {true, 3, "microphone", audio::Select{}}));
    TEST_CHECK(!matchesAudioDevice(state, {false, 3, "microphone", audio::Select{}}));
    TEST_CHECK(!matchesAudioDevice(state, {false, 4, "hdmi", audio::Select{}}));
    TEST_CHECK(matchesAudioDevice(state, {false, 2, "headphones", audio::Select{}}));
    state.defaultSinkId = 2;
    TEST_CHECK(!matchesAudioDevice(state, balance));
    state.defaultSinkId = 1;
    state.sinks.front().name = "replacement";
    TEST_CHECK(!matchesAudioDevice(state, balance));
    state.sinks.clear();
    TEST_CHECK(!matchesAudioDevice(state, balance));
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

  void testCardSelection() {
    namespace audio = pollen::desktop::ipc::audio;
    struct Capture {
      int generation = 0;
      int writes = 0;
      std::int32_t index = -1;
      std::int32_t device = -1;
      bool save = false;
    } capture;
    // Drive the same device interface as a PipeWire proxy without a daemon.
    const pw_device_methods methods{
        .version = PW_VERSION_DEVICE_METHODS,
        .enum_params = [](void* data, int, std::uint32_t id, std::uint32_t, std::uint32_t,
                          const spa_pod*) { return static_cast<Capture*>(data)->generation + static_cast<int>(id); },
        .set_param =
            [](void* data, std::uint32_t id, std::uint32_t, const spa_pod* param) {
              auto& write = *static_cast<Capture*>(data);
              ++write.writes;
              write.save = false;
              if (id == SPA_PARAM_Profile) {
                return __extension__ spa_pod_parse_object(
                    param, SPA_TYPE_OBJECT_ParamProfile, nullptr, SPA_PARAM_PROFILE_index, SPA_POD_Int(&write.index),
                    SPA_PARAM_PROFILE_save, SPA_POD_Bool(&write.save)
                );
              }
              return __extension__ spa_pod_parse_object(
                  param, SPA_TYPE_OBJECT_ParamRoute, nullptr, SPA_PARAM_ROUTE_index, SPA_POD_Int(&write.index),
                  SPA_PARAM_ROUTE_device, SPA_POD_Int(&write.device), SPA_PARAM_ROUTE_save, SPA_POD_Bool(&write.save)
              );
            },
    };
    spa_interface iface{PW_TYPE_INTERFACE_Device, PW_VERSION_DEVICE, {&methods, &capture}};
    auto* proxy = reinterpret_cast<pw_device*>(&iface);
    const spa_dict_item properties[] = {
        {PW_KEY_MEDIA_CLASS, "Audio/Device"},
        {PW_KEY_OBJECT_SERIAL, "87"},
        {PW_KEY_DEVICE_NAME, "card"},
        {PW_KEY_DEVICE_DESCRIPTION, "Built-in Audio"}
    };
    spa_dict props{.n_items = std::size(properties), .items = properties};
    spa_param_info parameters[] = {
        {SPA_PARAM_EnumProfile, SPA_PARAM_INFO_READ},
        {SPA_PARAM_Profile, SPA_PARAM_INFO_READWRITE},
        {SPA_PARAM_EnumRoute, SPA_PARAM_INFO_READ},
        {SPA_PARAM_Route, SPA_PARAM_INFO_READWRITE}
    };
    const pw_device_info info{
        .change_mask = PW_DEVICE_CHANGE_MASK_ALL,
        .props = &props,
        .params = parameters,
        .n_params = std::size(parameters)
    };
    AudioCard card;
    TEST_CHECK(card.refresh(proxy, info));
    auto profile = [&](std::uint32_t id, int index, const char* name,
                       unsigned availability = SPA_PARAM_AVAILABILITY_unknown) {
      std::array<std::uint8_t, 256> data{};
      spa_pod_builder builder{.data = data.data(), .size = data.size()};
      spa_pod_frame frame{};
      spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamProfile, id);
      spa_pod_builder_add(
          &builder, SPA_PARAM_PROFILE_index, SPA_POD_Int(index), SPA_PARAM_PROFILE_name, SPA_POD_String(name),
          SPA_PARAM_PROFILE_available, SPA_POD_Id(availability), 0
      );
      card.update(static_cast<int>(id), id, static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame)));
    };
    profile(SPA_PARAM_EnumProfile, 0, "off");
    profile(SPA_PARAM_EnumProfile, 11, "hdmi", SPA_PARAM_AVAILABILITY_no);
    TEST_CHECK(!card.profiles());
    profile(SPA_PARAM_EnumProfile, 6, "duplex");
    profile(SPA_PARAM_Profile, 0, "off");
    card.publish();
    const auto* current = card.profiles();
    TEST_CHECK(current && current->profiles.active == 0 && current->profiles.options.size() == 2);
    TEST_CHECK(current->label == "Built-in Audio" && current->serial == 87);
    TEST_CHECK(!card.setProfile(proxy, {audio::Selector::Profile, 88, 6, "duplex"}));
    TEST_CHECK(!card.setProfile(proxy, {audio::Selector::Profile, 87, 11, "hdmi"}));
    TEST_CHECK(card.setProfile(proxy, {audio::Selector::Profile, 87, 6, "duplex"}));
    TEST_CHECK(capture.writes == 1 && capture.index == 6 && capture.save);

    auto port = [&](int index, const char* name, int device, unsigned direction, int mode,
                    unsigned availability = SPA_PARAM_AVAILABILITY_yes) {
      std::array<std::uint8_t, 512> data{};
      spa_pod_builder builder{.data = data.data(), .size = data.size()};
      spa_pod_frame frame{};
      spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_EnumRoute);
      spa_pod_builder_add(
          &builder, SPA_PARAM_ROUTE_index, SPA_POD_Int(index), SPA_PARAM_ROUTE_name, SPA_POD_String(name),
          SPA_PARAM_ROUTE_direction, SPA_POD_Id(direction), SPA_PARAM_ROUTE_available, SPA_POD_Id(availability), 0
      );
      spa_pod_builder_prop(&builder, SPA_PARAM_ROUTE_devices, 0);
      spa_pod_builder_array(&builder, sizeof(int), SPA_TYPE_Int, 1, &device);
      spa_pod_builder_prop(&builder, SPA_PARAM_ROUTE_profiles, 0);
      spa_pod_builder_array(&builder, sizeof(int), SPA_TYPE_Int, 1, &mode);
      card.update(
          SPA_PARAM_EnumRoute, SPA_PARAM_EnumRoute, static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame))
      );
    };
    auto sink = node(4, "Audio/Sink", "analog");
    sink->profileDevice = 7;
    const PipeWireDeviceRoute routes[] = {{.index = 4, .device = 7, .direction = SPA_DIRECTION_OUTPUT}};
    parameters[1].flags ^= SPA_PARAM_INFO_SERIAL;
    parameters[2].flags ^= SPA_PARAM_INFO_SERIAL;
    TEST_CHECK(card.refresh(proxy, info));
    port(4, "speakers", 7, SPA_DIRECTION_OUTPUT, 6);
    port(5, "unplugged", 7, SPA_DIRECTION_OUTPUT, 6, SPA_PARAM_AVAILABILITY_no);
    port(6, "mic", 7, SPA_DIRECTION_INPUT, 6);
    port(7, "second", 9, SPA_DIRECTION_OUTPUT, 6);
    port(8, "other-profile", 7, SPA_DIRECTION_OUTPUT, 11);
    profile(SPA_PARAM_Profile, 6, "duplex");
    port(10, "headphones", 7, SPA_DIRECTION_OUTPUT, 6, SPA_PARAM_AVAILABILITY_unknown);
    card.publish();
    const auto choices = card.ports(*sink, routes);
    TEST_CHECK(choices.active == 4 && choices.options.size() == 2 && choices.options.back().name == "headphones");
    const audio::HardwareChange change{audio::Selector::Port, sink->serial, 10, "headphones"};
    TEST_CHECK(!card.setPort(proxy, *sink, routes, {audio::Selector::Port, sink->serial, 10, "other"}));
    TEST_CHECK(card.setPort(proxy, *sink, routes, change));
    TEST_CHECK(capture.writes == 2 && capture.index == 10 && capture.device == 7 && capture.save);
    // A hotplug invalidates the old enumeration, including replies still in flight.
    capture.generation = 100;
    parameters[2].flags ^= SPA_PARAM_INFO_SERIAL;
    TEST_CHECK(card.refresh(proxy, info));
    port(4, "speakers", 7, SPA_DIRECTION_OUTPUT, 6);
    port(10, "headphones", 7, SPA_DIRECTION_OUTPUT, 6);
    TEST_CHECK(card.ports(*sink, routes) == choices && !card.setPort(proxy, *sink, routes, change));
    card.publish();
    TEST_CHECK(card.ports(*sink, routes).options.empty() && !card.setPort(proxy, *sink, routes, change));
    TEST_CHECK(card.profiles() && card.profiles()->profiles.active == 6);
    parameters[1].flags = SPA_PARAM_INFO_READ;
    TEST_CHECK(card.refresh(proxy, info));
    TEST_CHECK(!card.profiles());
  }

  void testHardwareRequests() {
    namespace audio = pollen::desktop::ipc::audio;
    using nlohmann::json;
    for (auto selector : {audio::Selector::Port, audio::Selector::Profile}) {
      const auto request = json::parse(json(audio::HardwareChange{selector, 33, 0, "name"}).dump());
      const auto decoded = audio::parseAction(request);
      TEST_CHECK(decoded && std::get<audio::HardwareChange>(*decoded).selector == selector);
      const auto* field = selector == audio::Selector::Port ? "port" : "profile";
      for (const auto& invalid : json::array({-1, 0.5, true, "0", 2147483648ULL})) {
        auto wrong = request;
        wrong[field] = invalid;
        TEST_CHECK(!audio::parseAction(wrong));
      }
      for (const auto& extra : json::array(
               {{{"serial", 0}}, {{"serial", -1}}, {{"name", ""}}, {{"mute", true}}, {{"profile", 1}, {"port", 2}}}
           )) {
        auto wrong = request;
        wrong.update(extra);
        TEST_CHECK(!audio::parseAction(wrong));
      }
    }
  }

  void testSystemSounds() {
    namespace audio = pollen::desktop::ipc::audio;
    using nlohmann::json;
    using pipewire_props::savedStreamVolume;
    TEST_NEAR(savedStreamVolume(R"({"mute":false,"channels":["UNK","UNK"],"volumes":[0.125,0.064]})"), 0.5F, 0.0001F);
    TEST_CHECK(savedStreamVolume(R"({"mute":true,"volumes":[0.125]})") == 0.F);
    for (const char* unset : {static_cast<const char*>(nullptr), "", "[]", "{}", R"({"volumes":[]})"}) {
      TEST_CHECK(savedStreamVolume(unset) == 1.F);
    }
    for (int percent = 0; percent <= 100; percent += 5) {
      const float volume = static_cast<float>(percent) / 100.F;
      TEST_NEAR(savedStreamVolume(pipewire_props::savedStreamVolumeJson(volume).c_str()), volume, 0.0001F);
      const auto decoded = audio::parseAction(json::parse(json(audio::SystemSounds{percent}).dump()));
      TEST_CHECK(decoded && std::get<audio::SystemSounds>(*decoded).percent == percent);
    }
    for (const auto& invalid : json::array({-1, 101, 0.5, true, "50", 18446744073709551615ULL})) {
      TEST_CHECK(!audio::parseAction({{"system-sounds", invalid}}));
    }
    TEST_CHECK(!audio::parseAction({{"system-sounds", 50}, {"serial", 1}}));
  }

  void testAudioRequests() {
    namespace audio = pollen::desktop::ipc::audio;
    using nlohmann::json;
    auto encode = [](audio::Change change) { return json::parse(json(audio::Request{true, 3, "mic", change}).dump()); };
    auto request = encode(audio::Select{});
    TEST_CHECK(audio::parseRequest(request));
    request["mute"] = true;
    TEST_CHECK(!audio::parseRequest(request));
    request.erase("select");
    TEST_CHECK(!audio::parseRequest(request));
    request = encode(audio::Select{});
    request["id"] = 4294967299ULL;
    TEST_CHECK(!audio::parseRequest(request));

    request = encode(audio::Balance{-100});
    TEST_CHECK(!audio::parseRequest(request));
    request["input"] = false;
    for (int value : {-100, 0, 100}) {
      request["balance"] = value;
      const auto decoded = audio::parseRequest(request);
      TEST_CHECK(decoded && std::get<audio::Balance>(decoded->change).percent == value);
    }
    for (const auto& invalid : json::array({-101, 101, 0.5, false, "10", 18446744073709551615ULL})) {
      request["balance"] = invalid;
      TEST_CHECK(!audio::parseRequest(request));
    }
    request["balance"] = 0;
    request["volume"] = 50;
    TEST_CHECK(!audio::parseRequest(request));
    request.erase("balance");
    TEST_CHECK(!audio::parseRequest(request));
  }

} // namespace

int main() {
  testDefaultsProgramOutputsAndCaptures();
  testAudioDeviceChanges();
  testStereoLevels();
  testSpeakerMap();
  testAudioRequests();
  testSystemSounds();
  testCardSelection();
  testHardwareRequests();
  return 0;
}
