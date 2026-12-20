#include "system/brightness/logind_backlight.h"

#include "core/log.h"
#include "dbus/system_bus.h"

#include <cstdlib>
#include <fstream>
#include <unistd.h>

namespace brightness {

  namespace {

    constexpr Logger kLog("brightness");
    const sdbus::ServiceName kLogindBusName{"org.freedesktop.login1"};
    constexpr auto kLogindManagerInterface = "org.freedesktop.login1.Manager";
    constexpr auto kLogindSessionInterface = "org.freedesktop.login1.Session";

    sdbus::ObjectPath resolveSessionPath(sdbus::IConnection& connection) {
      try {
        auto managerProxy =
            sdbus::createProxy(connection, kLogindBusName, sdbus::ObjectPath{"/org/freedesktop/login1"});

        if (const char* sessionId = std::getenv("XDG_SESSION_ID"); sessionId != nullptr && sessionId[0] != '\0') {
          try {
            sdbus::ObjectPath sessionPath;
            managerProxy->callMethod("GetSession")
                .onInterface(kLogindManagerInterface)
                .withArguments(std::string(sessionId))
                .storeResultsTo(sessionPath);
            return sessionPath;
          } catch (const sdbus::Error& e) {
            kLog.debug("failed to resolve logind session via XDG_SESSION_ID={}: {}", sessionId, e.what());
          }
        }

        sdbus::ObjectPath sessionPath;
        managerProxy->callMethod("GetSessionByPID")
            .onInterface(kLogindManagerInterface)
            .withArguments(static_cast<std::uint32_t>(::getpid()))
            .storeResultsTo(sessionPath);
        return sessionPath;
      } catch (const sdbus::Error& e) {
        kLog.warn("failed to resolve logind session: {}", e.what());
        return sdbus::ObjectPath{"/org/freedesktop/login1/session/auto"};
      }
    }

  } // namespace

  LogindBacklight::LogindBacklight(SystemBus* bus) {
    if (bus == nullptr) {
      return;
    }
    try {
      m_sessionPath = resolveSessionPath(bus->connection());
      m_sessionProxy = sdbus::createProxy(bus->connection(), kLogindBusName, m_sessionPath);
    } catch (const sdbus::Error& e) {
      kLog.warn("failed to create logind session proxy: {}", e.what());
    }
  }

  bool LogindBacklight::setBrightness(
      const std::string& displayId, const std::string& backlightName, const std::string& sysfsPath,
      std::uint32_t rawValue
  ) {
    const std::string& targetName = backlightName.empty() ? displayId : backlightName;
    if (m_sessionProxy != nullptr) {
      try {
        m_sessionProxy->callMethod("SetBrightness")
            .onInterface(kLogindSessionInterface)
            .withArguments(std::string("backlight"), targetName, rawValue);
        return true;
      } catch (const sdbus::Error& e) {
        kLog.warn("SetBrightness failed for '{}' via '{}': {}", displayId, targetName, e.what());
      }
    }
    return writeSysfs(sysfsPath, rawValue);
  }

  bool LogindBacklight::writeSysfs(const std::string& sysfsPath, std::uint32_t rawValue) const {
    const std::string brightnessPath = sysfsPath + "/brightness";
    std::ofstream file(brightnessPath);
    if (!file.is_open()) {
      kLog.warn("cannot open sysfs brightness file '{}'", brightnessPath);
      return false;
    }
    file << rawValue;
    file.close();
    if (file.fail()) {
      kLog.warn("failed to write brightness to '{}'", brightnessPath);
      return false;
    }
    return true;
  }

} // namespace brightness
