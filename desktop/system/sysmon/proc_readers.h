#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace sysmon {

  struct MemData {
    std::uint64_t totalKb{0};
    std::uint64_t usedKb{0};
    std::uint64_t swapTotalKb{0};
    std::uint64_t swapUsedKb{0};
  };

  struct NetIfaceBytes {
    std::uint64_t rx{0};
    std::uint64_t tx{0};
  };

  std::optional<MemData> readMemoryKb();
  std::optional<std::unordered_map<std::string, NetIfaceBytes>> readNetBytes();
  std::optional<std::array<double, 3>> readLoadAvg();

} // namespace sysmon
