#include "dbus/network/nm_portal.h"

#include <curl/curl.h>
#include <memory>
#include <sdbus-c++/Error.h>

namespace nm_portal {
  std::optional<NetworkPortal> read(const nm_dbus::VariantMap& properties) {
    constexpr std::uint32_t portal = 2; // NM_CONNECTIVITY_PORTAL, distinct from limited connectivity.
    auto state = properties.find("Connectivity");
    auto primary = properties.find("PrimaryConnection");
    auto enabled = properties.find("ConnectivityCheckEnabled");
    try {
      if (state == properties.end()
          || state->second.get<std::uint32_t>() != portal
          || primary == properties.end()
          || (enabled != properties.end() && !enabled->second.get<bool>())) {
        return std::nullopt;
      }
      NetworkPortal result;
      result.connection = primary->second.get<sdbus::ObjectPath>();
      if (result.connection.empty() || result.connection == "/") {
        return std::nullopt;
      }
      // This is the operator-configured probe. Only the user's browser follows the network redirect.
      if (auto it = properties.find("ConnectivityCheckUri"); it != properties.end()) {
        auto uri = it->second.get<std::string>();
        std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
        if ((uri.starts_with("http://") || uri.starts_with("https://"))
            && parsed
            && curl_url_set(parsed.get(), CURLUPART_URL, uri.c_str(), CURLU_DISALLOW_USER) == CURLUE_OK) {
          result.uri = std::move(uri);
        }
      }
      return result;
    } catch (const sdbus::Error&) {
      return std::nullopt;
    }
  }
} // namespace nm_portal
