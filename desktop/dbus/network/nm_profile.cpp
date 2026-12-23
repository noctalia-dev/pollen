#include "dbus/network/nm_profile.h"

#include "util/string_utils.h"

#include <arpa/inet.h>
#include <array>
#include <sdbus-c++/Error.h>

namespace nm_profile {
  namespace {
    using namespace nm_dbus;
    namespace wire = pollen::desktop::ipc::network;

    template <typename T> T value(const VariantMap& group, const char* key, const T& fallback = {}) {
      auto it = group.find(key);
      return it != group.end() ? it->second.get<T>() : fallback;
    }

    std::string dnsServers(const VariantMap& group, bool ipv6) {
      if (group.contains("dns-data")) {
        return StringUtils::join(value<std::vector<std::string>>(group, "dns-data"), ", ");
      }
      std::vector<std::string> servers;
      std::array<char, INET6_ADDRSTRLEN> buffer{};
      if (ipv6) {
        for (const auto& bytes : value<std::vector<std::vector<std::uint8_t>>>(group, "dns")) {
          if (bytes.size() == sizeof(in6_addr) && inet_ntop(AF_INET6, bytes.data(), buffer.data(), buffer.size())) {
            servers.emplace_back(buffer.data());
          }
        }
      } else {
        for (auto ip : value<std::vector<std::uint32_t>>(group, "dns")) {
          if (inet_ntop(AF_INET, &ip, buffer.data(), buffer.size())) {
            servers.emplace_back(buffer.data());
          }
        }
      }
      return StringUtils::join(servers, ", ");
    }

    wire::Ip readIp(const ConnectionSettings& settings, const char* key, bool ipv6) {
      auto it = settings.find(key);
      if (it == settings.end()) {
        return {};
      }
      const auto& group = it->second;
      std::vector<std::string> addresses;
      for (const auto& address : value<std::vector<VariantMap>>(group, "address-data")) {
        addresses.push_back(
            value<std::string>(address, "address") + "/" + std::to_string(value<std::uint32_t>(address, "prefix"))
        );
      }
      if (addresses.empty() && group.contains("addresses") && !group.contains("address-data")) {
        // Do not replace legacy-only address arrays we can't display.
        return {};
      }
      return {
          value<std::string>(group, "method"), StringUtils::join(addresses, ", "), value<std::string>(group, "gateway"),
          dnsServers(group, ipv6), value<bool>(group, "ignore-auto-dns")
      };
    }

    void writeIp(VariantMap& group, const wire::Ip& before, const wire::Ip& after, const wire::IpChanges& changes) {
      if (before.method != after.method) {
        group["method"] = sdbus::Variant{after.method};
      }
      // Legacy arrays take precedence over address-data and carry their own gateway.
      if (before.addresses != after.addresses || before.gateway != after.gateway) {
        group.erase("addresses");
      }
      if (before.addresses != after.addresses) {
        auto previous = value<std::vector<VariantMap>>(group, "address-data");
        std::vector<VariantMap> addresses;
        for (const auto& address : changes.addresses) {
          auto original = std::ranges::find_if(previous, [&](const VariantMap& item) {
            return value<std::string>(item, "address") == address.ip;
          });
          auto& item = addresses.emplace_back(original == previous.end() ? VariantMap{} : *original);
          item["address"] = sdbus::Variant{address.ip};
          item["prefix"] = sdbus::Variant{address.prefix};
        }
        group["address-data"] = sdbus::Variant{addresses};
      }
      if (before.gateway != after.gateway) {
        if (after.gateway.empty()) {
          group.erase("gateway");
        } else {
          group["gateway"] = sdbus::Variant{after.gateway};
        }
      }
      if (before.dns != after.dns) {
        group.erase("dns");
        group["dns-data"] = sdbus::Variant{changes.dns};
      }
      if (before.ignoreAutoDns != after.ignoreAutoDns) {
        group["ignore-auto-dns"] = sdbus::Variant{after.ignoreAutoDns};
      }
    }
  } // namespace

  std::optional<Profile> read(const ConnectionSettings& settings, std::uint64_t version) {
    auto conn = settings.find("connection");
    if (conn == settings.end()) {
      return std::nullopt;
    }
    try {
      const auto& group = conn->second;
      Profile profile;
      profile.uuid = value<std::string>(group, "uuid");
      profile.name = value<std::string>(group, "id");
      if (profile.uuid.empty() || profile.name.empty() || value<bool>(group, "read-only")) {
        return std::nullopt;
      }
      const auto type = value<std::string>(group, "type");
      if (type == kNmWiredConnectionType) {
        profile.kind = wire::wired;
      } else if (type == kNmCellularConnectionType) {
        profile.kind = wire::cellular;
      } else if (
          type == "802-11-wireless"
          && settings.contains(type)
          && value<std::string>(settings.at(type), "mode") != kNmWifiModeAp
      ) {
        profile.kind = wire::wifi;
      } else {
        return std::nullopt;
      }
      profile.version = version;
      profile.autoconnect = value<bool>(group, "autoconnect", true);
      profile.priority = value<std::int32_t>(group, "autoconnect-priority");
      profile.ipv4 = readIp(settings, "ipv4", false);
      profile.ipv6 = readIp(settings, "ipv6", true);
      return profile;
    } catch (const sdbus::Error&) {
      return std::nullopt;
    }
  }

  bool apply(ConnectionSettings& settings, const Profile& original, const Profile& updated) {
    if (updated.uuid != original.uuid
        || updated.name != original.name
        || updated.kind != original.kind
        || updated.version != original.version
        || updated.priority < wire::minPriority
        || updated.priority > wire::maxPriority) {
      return false;
    }
    auto v4 = wire::parseChanges(original.ipv4, updated.ipv4, false);
    auto v6 = wire::parseChanges(original.ipv6, updated.ipv6, true);
    if (!v4 || !v6) {
      return false;
    }
    if (original.autoconnect != updated.autoconnect) {
      settings["connection"]["autoconnect"] = sdbus::Variant{updated.autoconnect};
    }
    if (original.priority != updated.priority) {
      settings["connection"]["autoconnect-priority"] = sdbus::Variant{static_cast<std::int32_t>(updated.priority)};
    }
    if (original.ipv4 != updated.ipv4) {
      writeIp(settings["ipv4"], original.ipv4, updated.ipv4, *v4);
    }
    if (original.ipv6 != updated.ipv6) {
      writeIp(settings["ipv6"], original.ipv6, updated.ipv6, *v6);
    }
    return true;
  }
} // namespace nm_profile
