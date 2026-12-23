#pragma once

#include <string>

struct NetworkState;
struct CellularModemInfo;

namespace control_center {
  // Empty unless Wi-Fi is the primary connection.
  std::string currentWifiSsid(const NetworkState& state);
  std::string currentTitle(const NetworkState& state, const CellularModemInfo* modem);
  std::string currentDetail(const NetworkState& state, const std::string& externalIp, const CellularModemInfo* modem);
} // namespace control_center
