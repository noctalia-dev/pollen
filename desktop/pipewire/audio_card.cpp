#include "pipewire/audio_card.h"

#include "core/log.h"
#include "pipewire/audio_route_selection.h"
#include "pipewire/pipewire_props.h"

#include <algorithm>
#include <array>
#include <pipewire/device.h>
#include <pipewire/keys.h>
#include <spa/param/profile.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>

namespace {
  namespace audio = pollen::desktop::ipc::audio;
  constexpr Logger kLog("pipewire");

  // A missing constraint is unrestricted. A malformed array must never broaden a route.
  bool readIndices(const spa_pod* param, std::uint32_t key, std::vector<std::int32_t>& out) {
    const auto* prop = spa_pod_find_prop(param, nullptr, key);
    if (!prop) {
      return true;
    }
    std::uint32_t count = 0;
    if (!spa_pod_get_array(&prop->value, &count)
        || SPA_POD_ARRAY_VALUE_TYPE(&prop->value) != SPA_TYPE_Int
        || SPA_POD_ARRAY_VALUE_SIZE(&prop->value) != sizeof(std::int32_t)) {
      return false;
    }
    out.resize(count);
    return spa_pod_copy_array(&prop->value, SPA_TYPE_Int, out.data(), count) == count;
  }

  bool matches(const audio::Choices& choices, const audio::HardwareChange& change) {
    return std::ranges::any_of(choices.options, [&](const auto& option) {
      return option.index == change.index && option.name == change.name;
    });
  }
} // namespace

void AudioCard::identify(const spa_dict* props) {
  const auto media = pipewire_props::dictGet(props, PW_KEY_MEDIA_CLASS);
  if (!media.empty()) {
    m_audio = media == "Audio/Device";
  }
  m_card.serial = pipewire_props::parseUint64Or(pipewire_props::dictGet(props, PW_KEY_OBJECT_SERIAL), m_card.serial);
  if (auto name = pipewire_props::dictGet(props, PW_KEY_DEVICE_NAME); !name.empty()) {
    m_card.name = std::move(name);
  }
  if (auto label = pipewire_props::dictGet(props, PW_KEY_DEVICE_DESCRIPTION); !label.empty()) {
    m_card.label = std::move(label);
  } else if (m_card.label.empty()) {
    m_card.label = m_card.name;
  }
}

bool AudioCard::refresh(pw_device* proxy, const pw_device_info& info) {
  if (info.change_mask & PW_DEVICE_CHANGE_MASK_PROPS) {
    identify(info.props);
  }
  if (!m_audio || !m_card.serial || !(info.change_mask & PW_DEVICE_CHANGE_MASK_PARAMS)) {
    return false;
  }
  const auto params = std::span(info.params, info.n_params);
  auto flags = [params](std::uint32_t id) {
    const auto it = std::ranges::find(params, id, &spa_param_info::id);
    return it == params.end() ? 0U : it->flags;
  };
  // SPA_PARAM_INFO_SERIAL toggles for a changed parameter. Avoid reading every
  // profile and port on each volume event, which changes only Route.
  bool changed = false;
  auto refresh = [&](std::uint32_t id, Query& query) {
    const auto next = flags(id);
    if (query.flags == next) {
      return false;
    }
    changed = true;
    query.flags = next;
    query.sequence = -1;
    if (next & SPA_PARAM_INFO_READ) {
      query.sequence = pw_device_enum_params(proxy, 0, id, 0, UINT32_MAX, nullptr);
      if (query.sequence < 0) {
        kLog.warn("failed to query audio parameter {} for {}", id, m_card.name);
      }
    }
    return true;
  };
  m_portWritable = (flags(SPA_PARAM_Route) & SPA_PARAM_INFO_WRITE) != 0;
  if (refresh(SPA_PARAM_EnumProfile, m_profiles)) {
    m_nextProfiles.emplace();
  }
  if (refresh(SPA_PARAM_Profile, m_profile)) {
    m_nextProfile = -1;
  }
  if (refresh(SPA_PARAM_EnumRoute, m_routes)) {
    m_nextPorts.emplace();
  }
  return changed;
}

// Wait for the core sync after enumeration. Publishing each reply would briefly
// remove unrelated microphone choices when headphones are unplugged (testCardSelection).
void AudioCard::publish() {
  if (m_nextProfiles) {
    m_card.profiles.options = std::move(*m_nextProfiles);
    m_nextProfiles.reset();
  }
  if (m_nextProfile) {
    m_card.profiles.active = *m_nextProfile;
    m_nextProfile.reset();
  }
  if (m_nextPorts) {
    m_ports = std::move(*m_nextPorts);
    m_nextPorts.reset();
  }
}

void AudioCard::update(int sequence, std::uint32_t paramId, const spa_pod* param) {
  if (!param || sequence < 0) {
    return;
  }
  std::int32_t index = -1;
  std::uint32_t available = SPA_PARAM_AVAILABILITY_unknown;
  const char* name = nullptr;
  const char* label = nullptr;
  if (paramId == SPA_PARAM_Profile && sequence == m_profile.sequence && m_nextProfile) {
    if (__extension__ spa_pod_parse_object(
            param, SPA_TYPE_OBJECT_ParamProfile, nullptr, SPA_PARAM_PROFILE_index, SPA_POD_Int(&index)
        )
        >= 0) {
      m_nextProfile = index;
    }
  } else if (paramId == SPA_PARAM_EnumProfile && sequence == m_profiles.sequence && m_nextProfiles) {
    if (__extension__ spa_pod_parse_object(
            param, SPA_TYPE_OBJECT_ParamProfile, nullptr, SPA_PARAM_PROFILE_index, SPA_POD_Int(&index),
            SPA_PARAM_PROFILE_name, SPA_POD_String(&name), SPA_PARAM_PROFILE_description, SPA_POD_OPT_String(&label),
            SPA_PARAM_PROFILE_available, SPA_POD_OPT_Id(&available)
        ) >= 0
        && index >= 0
        && name
        && *name
        && available != SPA_PARAM_AVAILABILITY_no) {
      m_nextProfiles->push_back({index, name, label && *label ? label : name});
    }
  } else if (paramId == SPA_PARAM_EnumRoute && sequence == m_routes.sequence && m_nextPorts) {
    Port port{};
    if (__extension__ spa_pod_parse_object(
            param, SPA_TYPE_OBJECT_ParamRoute, nullptr, SPA_PARAM_ROUTE_index, SPA_POD_Int(&index),
            SPA_PARAM_ROUTE_direction, SPA_POD_Id(&port.direction), SPA_PARAM_ROUTE_name, SPA_POD_String(&name),
            SPA_PARAM_ROUTE_description, SPA_POD_OPT_String(&label), SPA_PARAM_ROUTE_available,
            SPA_POD_OPT_Id(&available)
        ) >= 0
        && index >= 0
        && name
        && *name
        && available != SPA_PARAM_AVAILABILITY_no
        && readIndices(param, SPA_PARAM_ROUTE_profiles, port.profiles)
        && readIndices(param, SPA_PARAM_ROUTE_devices, port.devices)) {
      port.choice = {index, name, label && *label ? label : name};
      m_nextPorts->push_back(std::move(port));
    }
  }
}

const audio::Card* AudioCard::profiles() const {
  if (!m_audio || !(m_profile.flags & SPA_PARAM_INFO_WRITE) || m_card.profiles.options.size() < 2) {
    return nullptr;
  }
  return &m_card;
}

audio::Choices AudioCard::ports(const PipeWireNodeData& node, AudioDeviceRoutes routes) const {
  audio::Choices choices;
  if (!m_audio || !m_portWritable || !node.serial || node.profileDevice < 0) {
    return choices;
  }
  const auto direction = pipewire_props::routeDirectionForMediaClass(node.mediaClass);
  const auto* active = activeAudioDeviceRoute(routes, direction, node.profileDevice);
  for (const auto& port : m_ports) {
    if (port.direction == direction
        && (port.devices.empty() || std::ranges::contains(port.devices, node.profileDevice))
        && (port.profiles.empty() || std::ranges::contains(port.profiles, m_card.profiles.active))) {
      if (active && active->index == port.choice.index) {
        choices.active = active->index;
      }
      choices.options.push_back(port.choice);
    }
  }
  if (choices.options.size() < 2) {
    choices.options.clear();
  }
  // Even a single port can change underneath a running microphone test.
  return choices;
}

bool AudioCard::setProfile(pw_device* proxy, const audio::HardwareChange& change) const {
  if (!proxy
      || m_nextProfiles
      || m_nextProfile
      || change.selector != audio::Selector::Profile
      || !profiles()
      || change.serial != m_card.serial
      || !matches(m_card.profiles, change)) {
    return false;
  }
  std::array<std::uint8_t, 128> buffer{};
  spa_pod_builder builder{.data = buffer.data(), .size = buffer.size()};
  spa_pod_frame frame{};
  spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamProfile, SPA_PARAM_Profile);
  spa_pod_builder_prop(&builder, SPA_PARAM_PROFILE_index, 0);
  spa_pod_builder_int(&builder, change.index);
  spa_pod_builder_prop(&builder, SPA_PARAM_PROFILE_save, 0);
  spa_pod_builder_bool(&builder, true);
  auto* pod = static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame));
  return pod && pw_device_set_param(proxy, SPA_PARAM_Profile, 0, pod) >= 0;
}

bool AudioCard::setPort(
    pw_device* proxy, const PipeWireNodeData& node, AudioDeviceRoutes routes, const audio::HardwareChange& change
) const {
  if (m_nextPorts
      || m_nextProfile
      || !proxy
      || change.selector != audio::Selector::Port
      || node.serial != change.serial
      || !matches(ports(node, routes), change)) {
    return false;
  }
  std::array<std::uint8_t, 128> buffer{};
  spa_pod_builder builder{.data = buffer.data(), .size = buffer.size()};
  spa_pod_frame frame{};
  spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_Route);
  spa_pod_builder_prop(&builder, SPA_PARAM_ROUTE_index, 0);
  spa_pod_builder_int(&builder, change.index);
  spa_pod_builder_prop(&builder, SPA_PARAM_ROUTE_device, 0);
  spa_pod_builder_int(&builder, node.profileDevice);
  spa_pod_builder_prop(&builder, SPA_PARAM_ROUTE_save, 0);
  spa_pod_builder_bool(&builder, true);
  auto* pod = static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame));
  return pod && pw_device_set_param(proxy, SPA_PARAM_Route, 0, pod) >= 0;
}
