#include "shell/control_center/tabs/network/current_connection.h"

#include "dbus/modem/modem_manager_service.h"
#include "dbus/network/external_ip_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/network/access_point_row.h"
#include "shell/control_center/tabs/network/network_status.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/collapsible.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <utility>

using namespace control_center;

namespace {

  constexpr auto kActionPendingTimeout = std::chrono::seconds(6);

} // namespace

CurrentConnectionCard::CurrentConnectionCard(
    INetworkService* network, ExternalIpService& externalIp, ModemManagerService* modem
)
    : m_network(network), m_externalIp(externalIp), m_modem(modem) {}

std::unique_ptr<Flex> CurrentConnectionCard::create(float scale) {
  auto current = std::make_unique<Collapsible>();
  m_row = current.get();
  applyExpandableRowStyle(*current, scale);
  auto header = makeExpandableRowHeader(scale);
  header->addChild(ui::glyph({.out = &m_icon, .glyphSize = kActionGlyphSize * scale}));
  header->addChild(
      ui::row(
          {.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm * scale, .flexGrow = 1.0F},
          ui::label(
              {.out = &m_title,
               .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .maxLines = 1}
          ),
          ui::label(
              {.out = &m_detail,
               .font = {.size = Style::fontSizeCaption * scale},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      )
  );
  auto action = makeRowActionButton(i18n::tr("control-center.connections.disconnect"), scale, [this] {
    if (m_actionPending) {
      return;
    }
    const bool wasConnected = m_network->state().connected;
    if (wasConnected) {
      m_network->disconnect();
    } else if (!m_network->activateWiredConnection()) {
      return;
    }
    beginPendingAction(wasConnected);
    PanelManager::instance().refresh();
  });
  m_actionButton = action.get();
  header->addChild(std::move(action));
  current->setHeader(std::move(header));
  auto connected = makeCardHeaderRow(i18n::tr("control-center.connections.connected"), scale);
  m_connectedHeader = connected.get();
  auto group = makeConnectionGroup(std::move(connected), scale);
  m_group = group.get();
  group->addChild(std::move(current));
  group->addChild(
      ui::row(
          {.out = &m_portalRow, .align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm * scale},
          ui::label({.text = i18n::tr("control-center.network.portal"), .font = {.size = Style::fontSizeBody * scale}}),
          makeRowActionButton(
              i18n::tr("control-center.network.sign-in"), scale, [this] { m_network->signIn(); }, &m_signIn
          ),
          makeRowActionButton(
              i18n::tr("control-center.network.check-again"), scale,
              [this] {
                if (m_network->checkConnectivity()) {
                  PanelManager::instance().refresh();
                }
              },
              &m_checkAgain
          )
      )
  );
  return group;
}

void CurrentConnectionCard::reset() {
  m_group = nullptr;
  m_connectedHeader = nullptr;
  m_row = nullptr;
  m_icon = nullptr;
  m_title = nullptr;
  m_detail = nullptr;
  m_actionButton = nullptr;
  m_portalRow = nullptr;
  m_signIn = nullptr;
  m_checkAgain = nullptr;
  m_ssid.clear();
  m_actionPending = false;
  m_actionPendingTimer.stop();
}

void CurrentConnectionCard::sync(bool listEmpty) {
  if (m_group == nullptr) {
    return;
  }
  const bool available = m_network != nullptr && m_network->available();
  if (!available) {
    m_group->setVisible(false);
    return;
  }
  const NetworkState& s = m_network->state();
  m_connectedHeader->setVisible(s.connected);
  m_portalRow->setVisible(s.portal.has_value());
  m_signIn->setVisible(s.portal && !s.portal->uri.empty());
  const bool checking = m_network->checkingConnectivity();
  m_checkAgain->setEnabled(!checking);
  m_checkAgain->setText(i18n::tr(checking ? "control-center.network.checking" : "control-center.network.check-again"));
  m_icon->setGlyph(network_display::glyphForState(s));
  m_icon->setColor(colorSpecFromRole(s.connected ? ColorRole::Primary : ColorRole::OnSurfaceVariant));
  if (m_actionPending) {
    const bool flipped = s.connected != m_actionPendingConnected;
    const bool timedOut = std::chrono::steady_clock::now() - m_actionPendingSince > kActionPendingTimeout;
    if (flipped || timedOut) {
      m_actionPending = false;
      m_actionPendingTimer.stop();
    }
  }
  const CellularModemInfo* modem = m_modem != nullptr ? m_modem->primaryModem() : nullptr;
  m_title->setText(currentTitle(s, modem));
  m_detail->setText(currentDetail(s, m_externalIp.externalIp(), modem));
  const bool canReconnectWired = !s.connected && m_network->canActivateWiredConnection();
  const bool hasAction = s.connected || canReconnectWired || m_actionPending;
  m_actionButton->setVisible(hasAction);
  m_group->setVisible(!listEmpty || hasAction || s.portal.has_value());
  m_actionButton->setText(
      s.connected ? i18n::tr("control-center.connections.disconnect") : i18n::tr("control-center.connections.connect")
  );
  m_actionButton->setEnabled(!m_actionPending);
}

void CurrentConnectionCard::rebuildDetails(float scale, const std::unordered_set<std::string>& expandedSsids) {
  m_ssid = m_network != nullptr ? currentWifiSsid(m_network->state()) : std::string{};
  auto details = m_ssid.empty() ? nullptr : makeWifiDetails(*m_network, m_ssid, scale);
  m_row->setExpandedImmediate(details && expandedSsids.contains(m_ssid));
  m_row->setBody(std::move(details));
}

bool CurrentConnectionCard::expanded() const { return m_row->expanded(); }

void CurrentConnectionCard::disconnect() {
  if (m_actionPending) {
    return;
  }
  m_network->disconnect();
  beginPendingAction(true);
  PanelManager::instance().refresh();
}

void CurrentConnectionCard::beginPendingAction(bool wasConnected) {
  m_actionPending = true;
  m_actionPendingConnected = wasConnected;
  m_actionPendingSince = std::chrono::steady_clock::now();
  m_actionPendingTimer.start(kActionPendingTimeout + std::chrono::milliseconds(50), [] {
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
  m_actionButton->setEnabled(false);
}
