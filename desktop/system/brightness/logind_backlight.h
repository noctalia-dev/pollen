#pragma once

#include <cstdint>
#include <memory>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <string>

class SystemBus;

namespace brightness {

  // Owns the logind Session proxy used for unprivileged backlight writes, falling back to direct
  // sysfs writes when logind is unavailable or rejects the call.
  class LogindBacklight {
  public:
    explicit LogindBacklight(SystemBus* bus);

    bool setBrightness(
        const std::string& displayId, const std::string& backlightName, const std::string& sysfsPath,
        std::uint32_t rawValue
    );

  private:
    bool writeSysfs(const std::string& sysfsPath, std::uint32_t rawValue) const;

    std::unique_ptr<sdbus::IProxy> m_sessionProxy;
    sdbus::ObjectPath m_sessionPath;
  };

} // namespace brightness
