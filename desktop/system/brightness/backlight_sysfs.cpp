#include "system/brightness/backlight_sysfs.h"

#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <dirent.h>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

  int typeRank(std::string_view type) {
    if (type == "raw") {
      return 0;
    }
    if (type == "platform") {
      return 1;
    }
    if (type == "firmware") {
      return 2;
    }
    return 3;
  }

  int namePenalty(std::string_view name) {
    if (name.starts_with("nvidia")) {
      return 2;
    }
    if (name.starts_with("acpi_video")) {
      return 1;
    }
    return 0;
  }

  bool hasOutputConnector(const WaylandConnection& wayland, std::string_view connectorName) {
    return !connectorName.empty()
        && std::ranges::any_of(wayland.outputs(), [connectorName](const WaylandOutput& output) {
             return output.connectorName == connectorName;
           });
  }

} // namespace

namespace brightness::sysfs {

  int readInt(const std::string& path) {
    std::ifstream file(path);
    int value = -1;
    if (file.is_open()) {
      file >> value;
    }
    return value;
  }

  float normalize(int currentRaw, int maxRaw) {
    if (currentRaw < 0 || maxRaw <= 0) {
      return 0.0F;
    }
    return std::clamp(static_cast<float>(currentRaw) / static_cast<float>(maxRaw), 0.0F, 1.0F);
  }

  float readBrightness(const std::string& sysfsPath, int maxRaw) {
    return normalize(readInt(sysfsPath + "/brightness"), maxRaw);
  }

  std::string readType(const std::string& sysfsPath) {
    std::ifstream file(sysfsPath + "/type");
    std::string type;
    if (!file.is_open()) {
      return {};
    }
    std::getline(file, type);
    return StringUtils::toLower(StringUtils::trim(type));
  }

  std::string_view extractDeviceName(std::string_view deviceSpec) {
    const auto lastSlash = deviceSpec.rfind('/');
    if (lastSlash != std::string_view::npos) {
      return deviceSpec.substr(lastSlash + 1);
    }
    return deviceSpec;
  }

  ConnectorResolution resolveConnector(const std::string& sysfsPath, const WaylandConnection& wayland) {
    std::error_code ec;
    const auto devicePath = fs::canonical(sysfsPath + "/device", ec);
    if (ec) {
      return {};
    }

    const std::string devicePathStr = devicePath.string();
    const std::string drmClassPath = "/sys/class/drm";
    DIR* dir = ::opendir(drmClassPath.c_str());
    if (dir == nullptr) {
      return {};
    }

    std::string match;
    while (auto* entry = ::readdir(dir)) {
      const std::string name = entry->d_name;
      const auto dashPos = name.find('-');
      if (dashPos == std::string::npos) {
        continue;
      }

      const std::string connector = name.substr(dashPos + 1);
      if (!hasOutputConnector(wayland, connector)) {
        continue;
      }

      const auto drmConnectorPath = fs::canonical(fs::path(drmClassPath) / name, ec);
      if (ec) {
        continue;
      }

      const std::string drmConnectorStr = drmConnectorPath.string();
      if (devicePathStr == drmConnectorStr || devicePathStr.starts_with(drmConnectorStr + "/")) {
        match = connector;
        break;
      }
    }
    ::closedir(dir);

    if (!match.empty()) {
      return {.connectorName = match, .exactDrmMatch = true};
    }

    for (const auto& output : wayland.outputs()) {
      if (output.connectorName.starts_with("eDP")) {
        return {.connectorName = output.connectorName, .exactDrmMatch = false};
      }
    }

    return {};
  }

  bool isBetterCandidate(const CandidateRank& current, const CandidateRank& next) {
    if (current.exactDrmMatch != next.exactDrmMatch) {
      return next.exactDrmMatch;
    }

    const int currentTypeRank = typeRank(current.type);
    const int nextTypeRank = typeRank(next.type);
    if (currentTypeRank != nextTypeRank) {
      return nextTypeRank < currentTypeRank;
    }

    const int currentPenalty = namePenalty(current.backlightName);
    const int nextPenalty = namePenalty(next.backlightName);
    if (currentPenalty != nextPenalty) {
      return nextPenalty < currentPenalty;
    }

    if (current.maxRaw != next.maxRaw) {
      return next.maxRaw > current.maxRaw;
    }

    return next.backlightName < current.backlightName;
  }

  std::vector<std::string> listDeviceNames() {
    std::vector<std::string> names;
    DIR* dir = ::opendir("/sys/class/backlight");
    if (dir == nullptr) {
      return names;
    }
    while (auto* entry = ::readdir(dir)) {
      std::string name = entry->d_name;
      if (name == "." || name == "..") {
        continue;
      }
      names.push_back(std::move(name));
    }
    ::closedir(dir);
    return names;
  }

} // namespace brightness::sysfs
