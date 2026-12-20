#include "system/sysmon/proc_readers.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace {

  std::uint64_t readZfsEvictableArcKb() {
    std::ifstream file{"/proc/spl/kstat/zfs/arcstats"};
    if (!file.is_open()) {
      return 0;
    }

    std::uint64_t arcSize = 0;
    std::uint64_t arcMin = 0;
    std::string line;
    while (std::getline(file, line)) {
      std::string key;
      std::uint32_t type = 0;
      std::uint64_t value = 0;

      std::istringstream iss{line};
      if (iss >> key >> type >> value) {
        if (key == "size") {
          arcSize = value;
        } else if (key == "c_min") {
          arcMin = value;
        }
      }
    }

    if (arcSize > arcMin) {
      return (arcSize - arcMin) / 1024;
    }
    return 0;
  }

} // namespace

namespace sysmon {

  std::optional<MemData> readMemoryKb() {
    std::ifstream file{"/proc/meminfo"};
    if (!file.is_open()) {
      return std::nullopt;
    }

    std::string key;
    std::uint64_t value_kb = 0;
    std::string unit;

    std::uint64_t totalKb = 0;
    std::uint64_t availableKb = 0;
    std::uint64_t swapTotalKb = 0;
    std::uint64_t swapFreeKb = 0;

    while (file >> key >> value_kb >> unit) {
      if (key == "MemTotal:") {
        totalKb = value_kb;
      } else if (key == "MemAvailable:") {
        availableKb = value_kb;
      } else if (key == "SwapTotal:") {
        swapTotalKb = value_kb;
      } else if (key == "SwapFree:") {
        swapFreeKb = value_kb;
      }

      // SwapFree appears last, after that there's nothing we need
      if (key == "SwapFree:") {
        break;
      }
    }

    if (totalKb == 0 || availableKb == 0 || availableKb > totalKb) {
      return std::nullopt;
    }

    std::uint64_t zfsArcKb = readZfsEvictableArcKb();
    availableKb = std::min(availableKb + zfsArcKb, totalKb);

    MemData data;
    data.totalKb = totalKb;
    data.usedKb = totalKb - availableKb;
    data.swapTotalKb = swapTotalKb;
    data.swapUsedKb = swapTotalKb > swapFreeKb ? swapTotalKb - swapFreeKb : 0;
    return data;
  }

  std::optional<std::unordered_map<std::string, NetIfaceBytes>> readNetBytes() {
    std::ifstream file{"/proc/net/dev"};
    if (!file.is_open()) {
      return std::nullopt;
    }

    std::unordered_map<std::string, NetIfaceBytes> result;
    std::string line;
    // Skip 2 header lines
    std::getline(file, line);
    std::getline(file, line);

    while (std::getline(file, line)) {
      const auto colonPos = line.find(':');
      if (colonPos == std::string::npos) {
        continue;
      }

      std::string iface = line.substr(0, colonPos);
      while (!iface.empty() && iface.front() == ' ') {
        iface.erase(iface.begin());
      }

      std::istringstream iss{line.substr(colonPos + 1)};
      std::uint64_t rxBytes = 0;
      std::uint64_t val = 0;
      iss >> rxBytes;
      // Skip 7 fields (rx_packets, errs, drop, fifo, frame, compressed, multicast)
      for (int i = 0; i < 7 && iss; ++i) {
        iss >> val;
      }
      std::uint64_t txBytes = 0;
      iss >> txBytes;

      if (rxBytes == 0 && txBytes == 0) {
        continue;
      }

      result[iface] = {rxBytes, txBytes};
    }

    return result;
  }

  std::optional<std::array<double, 3>> readLoadAvg() {
    std::ifstream file{"/proc/loadavg"};
    if (!file.is_open()) {
      return std::nullopt;
    }

    std::array<double, 3> la{};
    file >> la[0] >> la[1] >> la[2];
    if (file.fail()) {
      return std::nullopt;
    }
    return la;
  }

} // namespace sysmon
