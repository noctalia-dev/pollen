#include "pipewire/pipewire_props.h"

#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <nlohmann/json.hpp>
#include <pipewire/keys.h>
#include <spa/param/audio/raw.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>
#include <spa/utils/dict.h>

namespace {

  using pipewire_props::dictGet;
  using pipewire_props::ParsedPropsVolumes;

  constexpr auto kVolumeWriteGuardEpsilon = 0.02F;

  bool dictHas(const spa_dict* dict, const char* key) {
    return dict != nullptr && spa_dict_lookup(dict, key) != nullptr;
  }

  bool isTruthyPipeWireProp(std::string_view value) { return value == "true" || value == "1"; }

  template <std::integral T> T parseIntegerOr(const std::string& value, T fallback) {
    if (value.empty()) {
      return fallback;
    }
    T out = fallback;
    const auto* begin = value.data();
    const auto* end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(begin, end, out);
    if (ec != std::errc{} || ptr != end) {
      return fallback;
    }
    return out;
  }

  void parseVolumeArrayProp(const spa_pod_prop* prop, float& outVolume, std::uint32_t* outChannelCount = nullptr) {
    if (prop == nullptr) {
      return;
    }
    std::uint32_t nVals = 0;
    std::uint32_t choiceType = SPA_CHOICE_None;
    const spa_pod* inner = spa_pod_get_values(&prop->value, &nVals, &choiceType);
    (void)nVals;
    (void)choiceType;
    if (inner == nullptr) {
      return;
    }
    if (spa_pod_is_array(inner)) {
      const auto* arr = reinterpret_cast<const spa_pod_array*>(inner);
      const auto n = static_cast<std::uint32_t>(SPA_POD_ARRAY_N_VALUES(arr));
      const std::uint32_t elemSize = SPA_POD_ARRAY_VALUE_SIZE(arr);
      const std::uint32_t elemType = SPA_POD_ARRAY_VALUE_TYPE(arr);
      if (n > 0 && elemType == SPA_TYPE_Float && elemSize == sizeof(float)) {
        const auto* samples = static_cast<const float*>(SPA_POD_ARRAY_VALUES(arr));
        float maxVol = 0.0F;
        for (std::uint32_t i = 0; i < n; ++i) {
          const float cubic = samples[i];
          const float linear = std::cbrt(std::max(0.0F, cubic));
          maxVol = std::max(linear, maxVol);
        }
        outVolume = maxVol;
        if (outChannelCount != nullptr) {
          *outChannelCount = n;
        }
        return;
      }
    }
    float cubic = 0.0F;
    if (spa_pod_get_float(inner, &cubic) == 0) {
      outVolume = std::cbrt(std::max(0.0F, cubic));
      if (outChannelCount != nullptr) {
        *outChannelCount = 1;
      }
    }
  }

  void mergeParsedVolumesIntoNode(PipeWireNodeData& nd, const ParsedPropsVolumes& p) {
    if (p.hasChannel) {
      nd.volume = p.channelVol;
      nd.channelCount = p.channelCount;
    } else if (p.hasScalar) {
      nd.volume = p.scalarVol;
    } else if (p.hasSoft) {
      nd.volume = p.softVol;
    }
  }

} // namespace

namespace pipewire_props {

  std::string dictGet(const spa_dict* dict, const char* key) {
    if (dict == nullptr) {
      return {};
    }
    const char* val = spa_dict_lookup(dict, key);
    return val != nullptr ? std::string(val) : std::string{};
  }

  bool applyStreamFilterPropsFromDict(PipeWireNodeData& nd, const spa_dict* props, bool mergeOnly) {
    if (props == nullptr) {
      return false;
    }

    bool changed = false;
    auto updateStringField = [&](std::string& field, const char* key) {
      if (mergeOnly && !dictHas(props, key)) {
        return;
      }
      std::string value = dictGet(props, key);
      if (field != value) {
        field = std::move(value);
        changed = true;
      }
    };

    updateStringField(nd.linkGroup, PW_KEY_NODE_LINK_GROUP);
    updateStringField(nd.targetObject, PW_KEY_TARGET_OBJECT);
    updateStringField(nd.nodeTarget, "node.target");

    auto updateBoolField = [&](bool& field, const char* key) {
      if (mergeOnly && !dictHas(props, key)) {
        return;
      }
      const bool value = isTruthyPipeWireProp(dictGet(props, key));
      if (field != value) {
        field = value;
        changed = true;
      }
    };
    updateBoolField(nd.nodePassive, PW_KEY_NODE_PASSIVE);
    updateBoolField(nd.streamCaptureSink, "stream.capture.sink");
    if (nd.mediaClass == "Audio/Sink") {
      // Native null adapters can omit node.virtual. Honor an explicit value either way.
      if (dictHas(props, PW_KEY_NODE_VIRTUAL)) {
        updateBoolField(nd.nodeVirtual, PW_KEY_NODE_VIRTUAL);
      } else if (!nd.nodeVirtual && dictGet(props, PW_KEY_FACTORY_NAME) == "support.null-audio-sink") {
        nd.nodeVirtual = true;
        changed = true;
      }
    }
    return changed;
  }

  std::uint32_t parseUint32Or(const std::string& value, std::uint32_t fallback) {
    return parseIntegerOr(value, fallback);
  }

  std::uint64_t parseUint64Or(const std::string& value, std::uint64_t fallback) {
    return parseIntegerOr(value, fallback);
  }

  std::int32_t parseInt32Or(const std::string& value, std::int32_t fallback) { return parseIntegerOr(value, fallback); }

  std::optional<float> parseFloat(const std::string& value) {
    if (value.empty()) {
      return std::nullopt;
    }
    return StringUtils::parseDotDecimal<float>(value);
  }

  std::optional<bool> parseBool(const std::string& value) {
    if (value.empty()) {
      return std::nullopt;
    }
    if (value == "1" || value == "true" || value == "yes" || value == "on") {
      return true;
    }
    if (value == "0" || value == "false" || value == "no" || value == "off") {
      return false;
    }
    return std::nullopt;
  }

  bool applyClientPropsFromDict(PipeWireClientData& client, const spa_dict* props) {
    if (props == nullptr) {
      return false;
    }

    bool changed = false;
    auto assignIfBetter = [&changed](std::string& field, std::string value) {
      if (!value.empty() && field != value) {
        field = std::move(value);
        changed = true;
      }
    };

    std::string name = dictGet(props, "application.name");
    if (name.empty()) {
      name = dictGet(props, "client.name");
    }
    assignIfBetter(client.name, std::move(name));

    std::string appId = dictGet(props, "application.id");
    if (appId.ends_with(".desktop")) {
      appId.erase(appId.size() - std::string_view(".desktop").size());
    }
    assignIfBetter(client.appId, std::move(appId));

    assignIfBetter(client.binary, dictGet(props, "application.process.binary"));

    std::string iconName = dictGet(props, "application.icon-name");
    if (iconName.empty()) {
      iconName = dictGet(props, "node.icon-name");
    }
    assignIfBetter(client.iconName, std::move(iconName));

    return changed;
  }

  bool applyMixerLevels(PipeWireNodeData& node, const MixerLevels& levels) {
    node.mixerLevels = levels;
    const bool stereo = node.mediaClass == "Audio/Sink" && node.channelCount == 2 && levels.stereo.has_value();
    const float volume = stereo ? levels.stereo->volume() : levels.volume;
    const auto clamped = std::clamp(volume, 0.F, 1.5F);
    std::optional<float> balance;
    if (stereo) {
      // Retain the ratio through silence for the next volume increase (testSpeakerMap).
      balance = volume > 0.F ? levels.stereo->balance() : node.balance.value_or(0.F);
    }
    const bool changed =
        std::abs(node.volume - clamped) >= 0.0001F || node.balance != balance || node.swMute != levels.muted;
    node.volume = clamped;
    node.balance = balance;
    node.swMute = levels.muted;
    return changed;
  }

  bool applySpeakerMap(PipeWireNodeData& node, const spa_pod* props) {
    // Mono and surround devices can both have two mixer volume controls. Only channelMap
    // describes the actual speakers. It may arrive after mixer-api's first update (testSpeakerMap).
    const auto* prop = spa_pod_find_prop(props, nullptr, SPA_PROP_channelMap);
    if (!prop) {
      return false;
    }
    std::array<std::uint32_t, SPA_AUDIO_MAX_CHANNELS> positions{};
    const auto count = spa_pod_copy_array(&prop->value, SPA_TYPE_Id, positions.data(), SPA_AUDIO_MAX_CHANNELS);
    if (count == node.channelCount) {
      return false;
    }
    node.channelCount = count;
    if (node.mixerLevels) {
      applyMixerLevels(node, *node.mixerLevels);
    }
    return true;
  }

  void parsePropsObjectVolumeFields(const spa_pod* propsPod, ParsedPropsVolumes basis, ParsedPropsVolumes* out) {
    *out = basis;
    out->hasChannel = false;
    out->hasScalar = false;
    out->hasSoft = false;
    if (propsPod == nullptr) {
      return;
    }
    const auto* obj = reinterpret_cast<const spa_pod_object*>(propsPod);
    const spa_pod_prop* prop = nullptr;
    SPA_POD_OBJECT_FOREACH(obj, prop) {
      if (prop->key == SPA_PROP_channelVolumes) {
        parseVolumeArrayProp(prop, out->channelVol, &out->channelCount);
        out->hasChannel = true;
      } else if (prop->key == SPA_PROP_volume) {
        std::uint32_t nVals = 0;
        std::uint32_t choiceType = SPA_CHOICE_None;
        const spa_pod* inner = spa_pod_get_values(&prop->value, &nVals, &choiceType);
        (void)nVals;
        (void)choiceType;
        float cubic = 0.0F;
        if (inner != nullptr && spa_pod_get_float(inner, &cubic) == 0) {
          out->scalarVol = std::cbrt(std::max(0.0F, cubic));
          out->hasScalar = true;
        }
      } else if (prop->key == SPA_PROP_softVolumes) {
        parseVolumeArrayProp(prop, out->softVol);
        out->hasSoft = true;
      }
    }
  }

  float resolvedVolume(const ParsedPropsVolumes& p) {
    if (p.hasChannel) {
      return p.channelVol;
    }
    if (p.hasScalar) {
      return p.scalarVol;
    }
    if (p.hasSoft) {
      return p.softVol;
    }
    return -1.0F;
  }

  bool shouldRejectVolumeWrite(const PipeWireNodeData& nd, float candidateVol) {
    if (nd.lastWrittenVolume < 0.0F) {
      return false;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now >= nd.volumeWriteGuardUntil) {
      return false;
    }
    return std::abs(candidateVol - nd.lastWrittenVolume) > kVolumeWriteGuardEpsilon;
  }

  void confirmVolumeWrite(PipeWireNodeData& nd, float candidateVol) {
    if (nd.lastWrittenVolume < 0.0F) {
      return;
    }
    if (std::abs(candidateVol - nd.lastWrittenVolume) <= kVolumeWriteGuardEpsilon) {
      nd.volumeWriteGuardUntil = {};
    }
  }

  bool mergeIncomingVolumes(PipeWireNodeData& nd, const ParsedPropsVolumes& p) {
    const float candidate = resolvedVolume(p);
    if (candidate >= 0.0F && shouldRejectVolumeWrite(nd, candidate)) {
      return false;
    }
    mergeParsedVolumesIntoNode(nd, p);
    if (candidate >= 0.0F) {
      confirmVolumeWrite(nd, candidate);
    }
    return true;
  }

  // Device ParamRoute updates are per-direction; applying every route's volume to all nodes on the same
  // device.id merges playback and capture on combo hardware (see activeRouteForDirection).
  bool routeVolumeDirectionMatchesNode(std::string_view mediaClass, std::uint32_t routeDirection) {
    if (mediaClass == "Audio/Sink") {
      return routeDirection == SPA_DIRECTION_OUTPUT;
    }
    if (mediaClass == "Audio/Source") {
      return routeDirection == SPA_DIRECTION_INPUT;
    }
    return true;
  }

  void upsertRoute(std::vector<PipeWireDeviceRoute>& routes, PipeWireDeviceRoute route) {
    const std::int32_t lookupIndex = route.index >= 0 ? route.index : -1;
    if (lookupIndex < 0) {
      return;
    }
    const auto existing = std::ranges::find(routes, lookupIndex, &PipeWireDeviceRoute::index);
    if (existing == routes.end()) {
      routes.push_back(route);
      return;
    }
    *existing = route;
  }

  std::uint32_t routeDirectionForMediaClass(std::string_view mediaClass) {
    if (mediaClass == "Audio/Source") {
      return SPA_DIRECTION_INPUT;
    }
    if (mediaClass == "Audio/Sink") {
      return SPA_DIRECTION_OUTPUT;
    }
    return 0;
  }

  ParsedPropsVolumes volumeBasis(const PipeWireNodeData& nd) {
    return {
        .channelVol = nd.volume,
        .scalarVol = nd.volume,
        .softVol = nd.volume,
        .channelCount = nd.channelCount,
    };
  }

  std::optional<ParsedRoute> parseRouteParam(const spa_pod* param, std::uint32_t defaultDirection) {
    ParsedRoute out;
    out.route.direction = defaultDirection;
    // SPA parses this object through a GNU statement expression.
    if (__extension__ spa_pod_parse_object(
            param, SPA_TYPE_OBJECT_ParamRoute, nullptr, SPA_PARAM_ROUTE_index, SPA_POD_Int(&out.route.index),
            SPA_PARAM_ROUTE_direction, SPA_POD_Id(&out.route.direction), SPA_PARAM_ROUTE_device,
            SPA_POD_Int(&out.route.device), SPA_PARAM_ROUTE_priority, SPA_POD_OPT_Int(&out.route.priority),
            SPA_PARAM_ROUTE_props, SPA_POD_OPT_PodObject(&out.props)
        )
        < 0) {
      return std::nullopt;
    }
    out.route.available = SPA_PARAM_AVAILABILITY_unknown;
    if (const spa_pod_prop* availProp = spa_pod_find_prop(param, nullptr, SPA_PARAM_ROUTE_available);
        availProp != nullptr) {
      spa_pod_get_id(&availProp->value, &out.route.available);
    }
    if (out.props != nullptr) {
      const spa_pod_prop* prop = nullptr;
      const auto* propsObj = reinterpret_cast<const spa_pod_object*>(out.props);
      SPA_POD_OBJECT_FOREACH(propsObj, prop) {
        if (prop->key == SPA_PROP_mute) {
          bool routeMuted = false;
          if (spa_pod_get_bool(&prop->value, &routeMuted) == 0) {
            out.route.muted = routeMuted;
          }
        }
      }
    }
    return out;
  }

  float savedStreamVolume(const char* json) {
    const auto saved = nlohmann::json::parse(json != nullptr ? json : "", nullptr, false);
    if (!saved.is_object()) {
      return 1.0F;
    }
    if (const auto mute = saved.find("mute"); mute != saved.end() && *mute == true) {
      return 0.0F;
    }
    const auto volumes = saved.find("volumes");
    if (volumes == saved.end() || !volumes->is_array() || volumes->empty()) {
      return 1.0F;
    }
    float loudest = 0.0F;
    for (const auto& volume : *volumes) {
      if (volume.is_number()) {
        loudest = std::max(loudest, volume.get<float>());
      }
    }
    return std::cbrt(loudest);
  }

  std::string savedStreamVolumeJson(float volume) {
    return nlohmann::json{
        {"volume", 1.0},
        {"mute", false},
        {"channels", nlohmann::json::array({"MONO"})},
        {"volumes", nlohmann::json::array({volume * volume * volume})}
    }.dump();
  }

  std::string defaultMetadataNodeName(std::string_view val) {
    constexpr std::string_view kNameKey = "\"name\"";
    const auto namePos = val.find(kNameKey);
    if (namePos != std::string_view::npos) {
      const auto colonPos = val.find(':', namePos + kNameKey.size());
      if (colonPos != std::string_view::npos) {
        std::size_t i = colonPos + 1;
        while (i < val.size() && (val[i] == ' ' || val[i] == '\t')) {
          ++i;
        }
        if (i < val.size() && val[i] == '"') {
          const std::size_t v0 = i + 1;
          const auto v1 = val.find('"', v0);
          if (v1 != std::string_view::npos && v1 > v0) {
            return std::string(val.substr(v0, v1 - v0));
          }
        }
      }
    }

    std::string_view s = val;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n' || s.front() == '\r')) {
      s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r')) {
      s.remove_suffix(1);
    }
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
      s = s.substr(1, s.size() - 2);
      while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
      }
      while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
      }
    }
    if (!s.empty()) {
      const char c = s.front();
      if (c != '{' && c != '[') {
        return std::string(s);
      }
    }
    return {};
  }

} // namespace pipewire_props
