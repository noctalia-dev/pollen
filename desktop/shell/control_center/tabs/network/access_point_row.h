#pragma once

#include "dbus/network/network_types.h"
#include "ui/controls/collapsible.h"

#include <functional>
#include <memory>
#include <string>

class Flex;
class Glyph;
class INetworkService;
class Label;

// The disclosed part of a Wi-Fi network: its autoconnect priority and the button to forget it. Null for
// a network with neither.
std::unique_ptr<Flex> makeWifiDetails(INetworkService& network, const std::string& ssid, float scale);

class AccessPointRow : public Collapsible {
public:
  AccessPointRow(
      float scale, AccessPointInfo ap, INetworkService& network, bool prompting,
      std::function<void(const AccessPointInfo&)> onActivate, std::function<void()> onDisconnect
  );

  const std::string& ssid() const noexcept { return m_ap.ssid; }

  // Refresh the values that move while a scan runs: the signal glyph and percent.
  // Everything else about the row is structural and belongs to the list key.
  // Returns true when a value actually changed, i.e. the row needs relayout.
  bool syncLiveMetrics(const AccessPointInfo& ap);

private:
  AccessPointInfo m_ap;
  Glyph* m_signalGlyph = nullptr;
  Label* m_signalValue = nullptr;
};
