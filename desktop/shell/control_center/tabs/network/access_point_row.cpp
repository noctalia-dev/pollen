#include "shell/control_center/tabs/network/access_point_row.h"

#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <cstdint>
#include <utility>

using namespace control_center;

namespace {

  std::string percentText(std::uint8_t percent) { return std::to_string(static_cast<int>(percent)) + "%"; }

} // namespace

std::unique_ptr<Flex> makeWifiDetails(INetworkService& network, const std::string& ssid, float scale) {
  const auto priority = network.connectionPriority(ssid);
  const bool saved = network.hasSavedConnection(ssid);
  if (!priority && !saved) {
    return nullptr;
  }
  auto body = makeExpandableRowBody(scale);
  if (priority) {
    // Commit once when the user releases the stepper.
    body->addChild(makeExpandableRowDetail(
        i18n::tr("control-center.network.priority"),
        ui::stepper({
            .minValue = -999,
            .maxValue = 999,
            .step = 1,
            .value = priority,
            .scale = scale * (Style::controlHeightSm / Style::controlHeight),
            .onValueCommitted = [&network, ssid](int value) { network.setConnectionPriority(ssid, value); },
        }),
        scale
    ));
  }
  if (saved) {
    body->addChild(makeForgetRow(scale, [&network, ssid] {
      network.forgetSsid(ssid);
      PanelManager::instance().refresh();
    }));
  }
  return body;
}

AccessPointRow::AccessPointRow(
    float scale, AccessPointInfo ap, INetworkService& network, bool prompting,
    std::function<void(const AccessPointInfo&)> onActivate, std::function<void()> onDisconnect
)
    : m_ap(std::move(ap)) {
  applyExpandableRowStyle(*this, scale);

  auto header = makeExpandableRowHeader(scale);
  header->addChild(
      ui::glyph({
          .out = &m_signalGlyph,
          .glyph = network_display::wifiGlyphForSignal(m_ap.strength),
          .glyphSize = kActionGlyphSize * scale,
          .color = colorSpecFromRole((m_ap.active || prompting) ? ColorRole::Primary : ColorRole::OnSurface),
      })
  );
  header->addChild(
      ui::label({
          .text = m_ap.ssid,
          .font =
              {.size = Style::fontSizeBody * scale,
               .weight = (m_ap.active || prompting) ? FontWeight::SemiBold : FontWeight::Normal},
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .maxLines = 1,
          .flexGrow = 1.0F,
      })
  );
  if (m_ap.secured) {
    header->addChild(
        ui::glyph({
            .glyph = "lock",
            .glyphSize = Style::baseGlyphSize * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
  }
  header->addChild(
      ui::label({
          .out = &m_signalValue,
          .text = percentText(m_ap.strength),
          .font = {.size = Style::fontSizeCaption * scale},
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
      })
  );

  if (m_ap.active) {
    header->addChild(
        makeRowActionButton(i18n::tr("control-center.connections.disconnect"), scale, std::move(onDisconnect))
    );
  } else if (!prompting) {
    header->addChild(makeRowActionButton(
        i18n::tr("control-center.connections.connect"), scale,
        [this, activate = std::move(onActivate)] { activate(m_ap); }
    ));
  }
  auto details = makeWifiDetails(network, m_ap.ssid, scale);
  if (!details) {
    // Keep the action column aligned with rows that have a disclosure arrow.
    header->setPadding(0, kDisclosureWidth * scale, 0, 0);
  }
  setHeader(std::move(header));
  setBody(std::move(details));
}

bool AccessPointRow::syncLiveMetrics(const AccessPointInfo& ap) {
  bool changed = m_signalGlyph->setGlyph(network_display::wifiGlyphForSignal(ap.strength));
  changed = m_signalValue->setText(percentText(ap.strength)) || changed;
  m_ap.strength = ap.strength;
  return changed;
}
