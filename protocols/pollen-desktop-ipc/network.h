#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::ipc::network {
  inline constexpr auto page = "network";
  inline constexpr auto wifi = "wifi";
  inline constexpr auto wired = "wired";
  inline constexpr auto cellular = "cellular";
  inline constexpr auto automatic = "auto";
  inline constexpr auto manual = "manual";
  inline constexpr auto disabled = "disabled";
  inline constexpr int minPriority = -999;
  inline constexpr int maxPriority = 999;

  // Only the editable, non-secret part of a saved connection crosses the desktop socket.
  struct Ip {
    std::string method, addresses, gateway, dns;
    bool ignoreAutoDns = false;
    bool operator==(const Ip&) const = default;
  };

  struct Profile {
    std::string uuid, name, kind;
    std::uint64_t version = 0;
    bool autoconnect = true;
    int priority = 0;
    Ip ipv4, ipv6;
    bool operator==(const Profile&) const = default;
  };

  enum class IpError { Method, Address, Gateway, Dns };
  struct Address {
    std::string ip;
    std::uint32_t prefix;
  };
  struct IpChanges {
    std::vector<Address> addresses;
    std::vector<std::string> dns;
  };
  [[nodiscard]] bool editable(const Ip& ip);
  [[nodiscard]] std::expected<IpChanges, IpError> parseChanges(const Ip& before, const Ip& after, bool ipv6);

  inline constexpr auto unavailable = "network state unavailable";
  inline constexpr auto invalidStatus = "invalid network status";
  inline constexpr auto pending = "pending";
  inline constexpr auto saved = "saved";
  inline constexpr auto failed = "failed";
  inline constexpr auto stale = "stale";
  inline constexpr auto denied = "denied";
  inline constexpr auto unconfirmed = "unconfirmed";

  struct Status {
    bool managed = false;
    std::vector<Profile> profiles;
    std::string operation, result;
    bool operator==(const Status&) const = default;
  };

  struct Edit {
    Profile original, updated;
    std::string token;
  };
  // Whether an editor shows the address and gateway fields for the chosen method.
  [[nodiscard]] bool showsAddresses(const Ip& original, const Ip& draft);
  // Editors keep typed values when the method changes. This drops the ones the final choice hides.
  [[nodiscard]] Profile profileForSave(const Edit& draft);
} // namespace pollen::desktop::ipc::network
