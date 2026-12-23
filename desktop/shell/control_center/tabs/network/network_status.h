#pragma once

#include <string>

struct NetworkState;
struct CellularModemInfo;

namespace control_center {
  std::string currentTitle(const NetworkState& state, const CellularModemInfo* modem);
  std::string currentDetail(const NetworkState& state, const std::string& externalIp, const CellularModemInfo* modem);
} // namespace control_center
