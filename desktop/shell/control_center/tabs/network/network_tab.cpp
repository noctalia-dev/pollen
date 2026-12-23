#include "shell/control_center/tabs/network/network_tab.h"

#include "core/ui_phase.h"
#include "dbus/modem/modem_manager_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/control_center/tabs/network/access_point_row.h"
#include "shell/control_center/tabs/network/network_status.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/collapsible.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  // Active first, then by signal band, then by name. Ordering on the raw strength,
  // as the services do, reshuffles rows on every scan update, moving the row you are
  // aiming at out from under the pointer.
  std::vector<AccessPointInfo> sortedAccessPoints(std::vector<AccessPointInfo> aps) {
    std::ranges::sort(aps, [](const AccessPointInfo& a, const AccessPointInfo& b) {
      if (a.active != b.active) {
        return a.active;
      }
      const int bandA = network_display::wifiSignalBand(a.strength);
      const int bandB = network_display::wifiSignalBand(b.strength);
      if (bandA != bandB) {
        return bandA > bandB;
      }
      return a.ssid < b.ssid;
    });
    return aps;
  }

} // namespace

NetworkTab::NetworkTab(
    INetworkService* network, NetworkSecretAgent* secrets, ExternalIpService* externalIp, ModemManagerService* modem
)
    : m_network(network), m_modem(modem), m_current(network, *externalIp, modem), m_prompt(network, secrets),
      m_wifiRadio(network), m_vpn(network), m_cellular(network, modem) {}

std::unique_ptr<Flex> NetworkTab::create() {
  const float scale = contentScale();

  auto tab = ui::column({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });
  tab->addChild(m_current.create(scale));

  auto listScroll = ui::scrollView({
      .out = &m_listScroll,
      .contentScale = contentScale(),
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& scrollView) {
        scrollView.clearFill();
        scrollView.clearBorder();
      },
  });
  // Requests without a matching network (including VPNs) use the top of the scroll view.
  Flex* scrollContent = listScroll->content();
  scrollContent->setDirection(FlexDirection::Vertical);
  scrollContent->setAlign(FlexAlign::Stretch);
  scrollContent->setGap(Style::spaceMd * scale);
  scrollContent->addChild(m_prompt.create(*m_listScroll, scale));
  scrollContent->addChild(
      ui::column({
          .out = &m_list,
          .align = FlexAlign::Stretch,
          .gap = Style::spaceMd * scale,
      })
  );

  tab->addChild(std::move(listScroll));
  return tab;
}

void NetworkTab::setActive(bool active) {
  if (!active) {
    return;
  }
  if (m_network != nullptr) {
    m_network->requestScan();
  }
  m_prompt.requestFocus();
}

void NetworkTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }
  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
  m_prompt.sync();
  rebuildApList(renderer);
  syncApRows();
  m_cellular.sync();
  m_current.sync();
  m_wifiRadio.sync();
  m_rootLayout->layout(renderer);
}

void NetworkTab::doUpdate(Renderer& renderer) {
  m_prompt.sync();
  rebuildApList(renderer);
  m_prompt.focusPending();
  // A signal percent's text changes its width, so the list has to be laid out again.
  bool listChanged = syncApRows();
  listChanged = m_cellular.sync() || listChanged;
  if (listChanged && m_list != nullptr) {
    m_list->layout(renderer);
  }
  m_current.sync();
  m_wifiRadio.sync();
}

void NetworkTab::onClose() {
  m_rootLayout = nullptr;
  m_current.reset();
  m_prompt.reset();
  m_listScroll = nullptr;
  m_list = nullptr;
  m_wifiRadio.reset();
  m_cellular.reset();
  m_apRows.clear();
  m_lastStructureKey.clear();
  m_lastListWidth = -1.0F;
}

bool NetworkTab::networkAvailable() const noexcept { return m_network != nullptr && m_network->available(); }

// Identity of the built list: which rows exist, in which order, which controls
// each carries, and how each activates. The signal strength is absent by design:
// it refreshes in place through syncApRows(), so a scan update no longer tears the
// list down. Access points arrive sorted, so a change in row order changes the key.
std::string
NetworkTab::structureKey(const std::vector<AccessPointInfo>& aps, const std::vector<VpnConnectionInfo>& vpns) const {
  std::string key;
  for (const auto& ap : aps) {
    key += ap.ssid;
    key.push_back(':');
    key += ap.secured ? '1' : '0';
    key.push_back(':');
    key += static_cast<char>('0' + static_cast<int>(ap.keyManagement));
    key.push_back(':');
    key += ap.active ? '1' : '0';
    key.push_back(':');
    key += (m_network != nullptr && m_network->hasSavedConnection(ap.ssid)) ? '1' : '0';
    if (const auto priority = m_network != nullptr ? m_network->connectionPriority(ap.ssid) : std::nullopt) {
      key.push_back(':');
      key += std::to_string(*priority);
    }
    key.push_back('\n');
  }
  key += "---\n";
  for (const auto& vpn : vpns) {
    key += vpn.path;
    key.push_back(':');
    key += vpn.name;
    key.push_back(':');
    key += vpn.active ? '1' : '0';
    key.push_back('\n');
  }
  const bool wirelessEnabled = m_network != nullptr && m_network->state().wirelessEnabled;
  key += "avail:";
  key += networkAvailable() ? '1' : '0';
  key += "\nvis:";
  key += m_vpn.rowsVisible() ? '1' : '0';
  key += "\nwifi:";
  key += wirelessEnabled ? '1' : '0';
  if (m_network != nullptr) {
    key += m_network->state().connected ? "\nconnected" : "\noffline";
    key += "\nactive:" + currentWifiSsid(m_network->state());
  }
  if (const auto ssid = m_prompt.networkSsid()) {
    key += "\nprompt:" + *ssid;
  }
  key += "\nhotspot:";
  key += (m_network != nullptr && m_network->state().hotspotActive) ? '1' : '0';
  // Cellular rows live-sync their state/signal, so only the structural
  // identity (which modems exist) belongs to the key.
  key += "\ncellular:\n";
  if (m_modem != nullptr) {
    for (const auto& modem : m_modem->modems()) {
      key += modem.path;
      key.push_back(':');
      key += modem.name;
      key.push_back('\n');
    }
  }
  return key;
}

void NetworkTab::rebuildApList(Renderer& renderer) {
  uiAssertNotRendering("NetworkTab::rebuildApList");
  if (m_list == nullptr || m_listScroll == nullptr) {
    return;
  }
  const float listWidth = m_listScroll->contentViewportWidth();
  if (listWidth <= 0.0F) {
    return;
  }

  std::vector<AccessPointInfo> aps;
  if (m_network != nullptr) {
    aps = sortedAccessPoints(m_network->accessPoints());
  }
  const auto& vpns = m_network != nullptr ? m_network->vpnConnections() : std::vector<VpnConnectionInfo>{};
  const std::string nextStructure = structureKey(aps, vpns);
  if (listWidth == m_lastListWidth && nextStructure == m_lastStructureKey) {
    return;
  }
  m_lastListWidth = listWidth;
  m_lastStructureKey = nextStructure;
  const float scale = contentScale();

  // Rebuilds (e.g. a priority change) must not fold the row the user is editing.
  std::unordered_set<std::string> expandedSsids;
  for (const auto& [ssid, row] : m_apRows) {
    if (row->expanded()) {
      expandedSsids.insert(ssid);
    }
  }

  if (m_current.expanded()) {
    expandedSsids.insert(m_current.ssid());
  }

  m_wifiRadio.dropControls();
  m_cellular.dropNodes();
  m_apRows.clear();

  // Keep the same inputs and focus when a scan reorders the rows. Park the form
  // outside the rebuilt list until we find its network again.
  m_prompt.park();
  while (!m_list->children().empty()) {
    m_list->removeChild(m_list->children().back().get());
  }

  m_current.rebuildDetails(scale, expandedSsids);

  if (!networkAvailable()) {
    m_list->addChild(
        ui::label({
            .text = i18n::tr("control-center.network.unavailable-title"),
            .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
            .color = colorSpecFromRole(ColorRole::OnSurface),
        })
    );
    m_list->addChild(
        ui::label({
            .text = i18n::tr("control-center.network.unavailable-detail"),
            .font = {.size = Style::fontSizeCaption * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
    m_list->layout(renderer);
    return;
  }

  auto section = [&](const std::string& title, std::unique_ptr<Node> controls) -> Flex& {
    auto header = makeCardHeaderRow(title, scale);
    // Match the row inset plus the action button's text padding.
    header->setPadding(0, 2 * Style::spaceSm * scale, 0, 0);
    header->addChild(std::move(controls));
    auto group = makeConnectionGroup(std::move(header), scale);
    auto& rows = *group;
    m_list->addChild(std::move(group));
    return rows;
  };

  const auto& state = m_network->state();
  auto& wifi = section(i18n::tr("control-center.network.wifi"), m_wifiRadio.createControls(scale));

  if (aps.empty()) {
    // When offline the connection summary already reports whether Wi-Fi is off.
    std::string emptyText;
    if (state.wirelessEnabled && m_current.ssid().empty()) {
      emptyText = i18n::tr("control-center.network.no-networks");
    }
    if (state.hotspotActive) {
      emptyText = i18n::tr("control-center.network.hotspot-active");
    } else if (!state.wirelessEnabled && state.connected) {
      emptyText = i18n::tr("control-center.network.wifi-off");
    }
    if (!emptyText.empty()) {
      wifi.addChild(
          ui::row(
              {.align = FlexAlign::Center,
               .paddingH = Style::spaceSm * scale,
               .minHeight = Style::controlHeight * scale},
              ui::label({
                  .text = std::move(emptyText),
                  .font = {.size = Style::fontSizeBody * scale},
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .flexGrow = 1.0F,
              })
          )
      );
    }
  } else {
    std::vector<AccessPointInfo> active;
    std::vector<AccessPointInfo> saved;
    std::vector<AccessPointInfo> available;
    for (const auto& ap : aps) {
      // The primary Wi-Fi network already has a summary and controls above the list.
      if (!m_current.ssid().empty() && ap.ssid == m_current.ssid()) {
        continue;
      }
      if (ap.active) {
        active.push_back(ap);
      } else if (m_network->hasSavedConnection(ap.ssid)) {
        saved.push_back(ap);
      } else {
        available.push_back(ap);
      }
    }

    auto addGroup = [&](const std::string& title, const std::vector<AccessPointInfo>& bucket) {
      if (bucket.empty()) {
        return;
      }
      auto group = makeConnectionGroup(makeCardHeaderRow(title, scale), scale);
      for (const auto& ap : bucket) {
        const bool prompting = m_prompt.belongsToRow(ap.ssid);
        auto row = std::make_unique<AccessPointRow>(
            scale, ap, *m_network, prompting,
            [this](const AccessPointInfo& clicked) {
              if (clicked.active) {
                return;
              }
              if (clicked.requiresCredentials() && !m_network->hasSavedConnection(clicked.ssid)) {
                m_prompt.show(clicked);
                PanelManager::instance().refresh();
                return;
              }
              m_network->activateAccessPoint(clicked);
            },
            [this] { m_current.disconnect(); }
        );
        row->setExpandedImmediate(expandedSsids.contains(ap.ssid));
        m_apRows.emplace(row->ssid(), row.get());
        if (prompting) {
          auto form = makeExpandableRowBody(scale);
          form->addChild(m_prompt.takeForRow());
          auto selected = ui::column({.align = FlexAlign::Stretch}, std::move(row), std::move(form));
          if (m_prompt.focusRequested()) {
            m_listScroll->requestScrollIntoView(selected.get());
          }
          group->addChild(std::move(selected));
        } else {
          group->addChild(std::move(row));
        }
      }
      m_list->addChild(std::move(group));
    };

    addGroup(i18n::tr("control-center.connections.connected"), active);
    addGroup(i18n::tr("control-center.network.saved"), saved);
    addGroup(i18n::tr("control-center.network.available"), available);
  }

  if (!vpns.empty()) {
    auto& vpnGroup = section(i18n::tr("control-center.network.vpns"), m_vpn.createSwitch(vpns, scale));
    m_vpn.addRows(vpnGroup, vpns, scale);
  }

  if (m_modem != nullptr && !m_modem->modems().empty()) {
    auto& cellular = section(i18n::tr("control-center.network.cellular"), m_cellular.createSwitch(scale));
    m_cellular.addRows(cellular, scale);
  }
  m_list->layout(renderer);
}

bool NetworkTab::syncApRows() {
  if (m_network == nullptr || m_apRows.empty()) {
    return false;
  }
  bool changed = false;
  for (const auto& ap : m_network->accessPoints()) {
    const auto it = m_apRows.find(ap.ssid);
    if (it != m_apRows.end() && it->second->syncLiveMetrics(ap)) {
      changed = true;
    }
  }
  return changed;
}

void NetworkTab::onPanelCardOpacityChanged(float opacity) { m_prompt.setSurfaceOpacity(opacity); }
