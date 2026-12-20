#pragma once

#include <string>
#include <string_view>
#include <vector>

class WaylandConnection;

// Sysfs backlight reading, DRM connector resolution, and candidate ranking.
namespace brightness::sysfs {

  struct ConnectorResolution {
    std::string connectorName;
    bool exactDrmMatch = false;
  };

  struct CandidateRank {
    bool exactDrmMatch = false;
    std::string_view type;
    std::string_view backlightName;
    int maxRaw = 0;
  };

  int readInt(const std::string& path);
  float normalize(int currentRaw, int maxRaw);
  float readBrightness(const std::string& sysfsPath, int maxRaw);
  std::string readType(const std::string& sysfsPath);
  std::string_view extractDeviceName(std::string_view deviceSpec);
  ConnectorResolution resolveConnector(const std::string& sysfsPath, const WaylandConnection& wayland);
  bool isBetterCandidate(const CandidateRank& current, const CandidateRank& next);
  std::vector<std::string> listDeviceNames();

} // namespace brightness::sysfs
