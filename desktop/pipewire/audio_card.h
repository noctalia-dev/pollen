#pragma once

#include "pollen-desktop-ipc/audio.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct PipeWireDeviceRoute;
struct PipeWireNodeData;
struct pw_device;
struct pw_device_info;
struct spa_dict;
struct spa_pod;

// The device owns the supported profiles and routes. A node only identifies which
// of the active profile's routes it can use.
class AudioCard {
public:
  void identify(const spa_dict* props);
  [[nodiscard]] bool refresh(pw_device* proxy, const pw_device_info& info);
  void publish();
  void update(int sequence, std::uint32_t paramId, const spa_pod* param);

  const pollen::desktop::ipc::audio::Card* profiles() const;
  pollen::desktop::ipc::audio::Choices
  ports(const PipeWireNodeData& node, std::span<const PipeWireDeviceRoute> routes) const;
  bool setProfile(pw_device* proxy, const pollen::desktop::ipc::audio::HardwareChange& change) const;
  bool setPort(
      pw_device* proxy, const PipeWireNodeData& node, std::span<const PipeWireDeviceRoute> routes,
      const pollen::desktop::ipc::audio::HardwareChange& change
  ) const;

private:
  struct Query {
    std::uint32_t flags = 0;
    int sequence = -1;
  };
  struct Port {
    pollen::desktop::ipc::audio::Choice choice;
    std::uint32_t direction;
    std::vector<std::int32_t> profiles;
    std::vector<std::int32_t> devices;
  };

  bool m_audio = false;
  bool m_portWritable = false;
  Query m_profiles;
  Query m_profile;
  Query m_routes;
  pollen::desktop::ipc::audio::Card m_card;
  std::vector<Port> m_ports;
  std::optional<std::vector<pollen::desktop::ipc::audio::Choice>> m_nextProfiles;
  std::optional<std::int32_t> m_nextProfile;
  std::optional<std::vector<Port>> m_nextPorts;
};
