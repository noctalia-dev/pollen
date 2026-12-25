#include "network.h"

#include <arpa/inet.h>
#include <charconv>
#include <ranges>

namespace pollen::desktop::ipc::network {
  namespace {
    std::string trim(std::string_view text) {
      auto start = text.find_first_not_of(" \t");
      if (start == text.npos) {
        return {};
      }
      return std::string(text.substr(start, text.find_last_not_of(" \t") - start + 1));
    }
  } // namespace

  bool editable(const Ip& ip) { return ip.method == automatic || ip.method == manual || ip.method == disabled; }

  bool showsAddresses(const Ip& original, const Ip& draft) {
    return draft.method == manual
        || (draft.method == automatic
            && original.method == automatic
            && (!original.addresses.empty() || !original.gateway.empty()));
  }

  Profile profileForSave(const Edit& draft) {
    auto profile = draft.updated;
    for (bool ipv6 : {false, true}) {
      auto& ip = ipv6 ? profile.ipv6 : profile.ipv4;
      const auto& original = ipv6 ? draft.original.ipv6 : draft.original.ipv4;
      if (ip.method == disabled) {
        ip = original.method == disabled ? original : Ip{.method = disabled};
      } else if (ip.method == automatic && !showsAddresses(original, ip)) {
        ip.addresses.clear();
        ip.gateway.clear();
      }
    }
    return profile;
  }

  std::expected<IpChanges, IpError> parseChanges(const Ip& before, const Ip& after, bool ipv6) {
    IpChanges result;
    if (before == after) {
      return result;
    }
    if (!editable(before) || !editable(after) || (after.method == disabled && after != Ip{.method = disabled})) {
      return std::unexpected(IpError::Method);
    }
    const auto valid = [ipv6](const std::string& ip) {
      in6_addr buffer{};
      return !ip.contains('\0') && inet_pton(ipv6 ? AF_INET6 : AF_INET, ip.c_str(), &buffer) == 1;
    };
    if (after.addresses.empty() && after.method == manual) {
      return std::unexpected(IpError::Address);
    }
    for (auto part : after.addresses | std::views::split(',')) {
      auto entry = trim(std::string_view(part));
      auto slash = entry.find('/');
      if (slash == entry.npos || !valid(entry.substr(0, slash))) {
        return std::unexpected(IpError::Address);
      }
      std::uint32_t prefix = 0;
      const auto* end = entry.data() + entry.size();
      auto [ptr, error] = std::from_chars(entry.data() + slash + 1, end, prefix);
      if (error != std::errc{} || ptr != end || prefix == 0 || prefix > (ipv6 ? 128U : 32U)) {
        return std::unexpected(IpError::Address);
      }
      result.addresses.push_back({entry.substr(0, slash), prefix});
    }
    if (!after.gateway.empty() && (result.addresses.empty() || !valid(after.gateway))) {
      return std::unexpected(IpError::Gateway);
    }
    // Preserve NetworkManager DNS URI extensions as long as that field wasn't edited.
    if (before.dns != after.dns) {
      for (auto part : after.dns | std::views::split(',')) {
        auto ip = trim(std::string_view(part));
        if (!valid(ip)) {
          return std::unexpected(IpError::Dns);
        }
        result.dns.push_back(std::move(ip));
      }
    }
    return result;
  }
} // namespace pollen::desktop::ipc::network
