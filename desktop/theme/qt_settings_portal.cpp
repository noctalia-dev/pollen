#include "theme/qt_settings_portal.h"

#include "core/log.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <sdbus-c++/sdbus-c++.h>
#include <string_view>
#include <utility>
#include <vector>

namespace pollen::desktop::theme {
  namespace {
    constexpr Logger kLog("qt-settings-portal");
    constexpr char kInterface[] = "org.freedesktop.impl.portal.Settings";
    constexpr char kGroup[] = "org.kde.kdeglobals.General";
    constexpr char kKey[] = "ColorScheme";
    using Groups = std::map<std::string, std::map<std::string, sdbus::Variant>>;

    bool matches(std::string_view pattern) {
      return pattern.empty()
          || pattern == kGroup
          || (pattern.ends_with('*') && std::string_view(kGroup).starts_with(pattern.substr(0, pattern.size() - 1)));
    }
  } // namespace

  QtSettingsPortal::QtSettingsPortal(sdbus::IConnection& connection)
      : m_object(sdbus::createObject(connection, sdbus::ObjectPath{"/org/freedesktop/portal/desktop"})) {
    m_object
        ->addVTable(
            sdbus::registerProperty("version").withGetter([] { return std::uint32_t{1}; }),
            sdbus::registerMethod("Read").implementedAs([this](const std::string& group, const std::string& key) {
              if (group != kGroup || key != kKey || m_scheme.empty()) {
                throw sdbus::Error(sdbus::Error::Name{"org.freedesktop.portal.Error.NotFound"}, "Unknown setting");
              }
              return sdbus::Variant(m_scheme);
            }),
            sdbus::registerMethod("ReadAll").implementedAs([this](const std::vector<std::string>& groups) {
              Groups result;
              if (!m_scheme.empty() && (groups.empty() || std::ranges::any_of(groups, matches))) {
                result[kGroup].emplace(kKey, m_scheme);
              }
              return result;
            }),
            sdbus::registerSignal("SettingChanged").withParameters<std::string, std::string, sdbus::Variant>()
        )
        .forInterface(kInterface);
    connection.requestName(sdbus::ServiceName{"org.freedesktop.impl.portal.desktop.pollen"});
  }

  QtSettingsPortal::~QtSettingsPortal() = default;

  void QtSettingsPortal::publish(std::string scheme, bool changed) {
    m_scheme = std::move(scheme);
    // Qt rereads kdeglobals on this signal even when the file stem stays the same (testLiveQtColors).
    if (changed) {
      try {
        m_object->emitSignal("SettingChanged")
            .onInterface(kInterface)
            .withArguments(kGroup, kKey, sdbus::Variant(m_scheme));
      } catch (const sdbus::Error& error) {
        kLog.warn("Could not notify the Settings portal: {}", error.what());
      }
    }
  }
} // namespace pollen::desktop::theme
