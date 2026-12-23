#include "shell/control_center/tabs/network/vpn_section.h"

#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

using namespace control_center;

std::unique_ptr<Node> VpnSection::createSwitch(const std::vector<VpnConnectionInfo>& vpns, float scale) {
  return ui::toggle({
      .checkedImmediate = m_rowsVisible,
      .toggleSize = ToggleSize::Medium,
      .scale = scale,
      .onChange = [this, vpns](bool checked) {
        if (!checked) {
          for (const auto& vpn : vpns) {
            if (vpn.active) {
              m_network->deactivateVpnConnection(vpn);
            }
          }
        }
        m_rowsVisible = checked;
        PanelManager::instance().refresh();
      },
  });
}

void VpnSection::addRows(Flex& group, const std::vector<VpnConnectionInfo>& vpns, float scale) {
  if (!m_rowsVisible) {
    return;
  }
  for (const auto& vpn : vpns) {
    group.addChild(
        ui::row(
            {.align = FlexAlign::Center,
             .gap = Style::spaceMd * scale,
             .paddingH = Style::spaceSm * scale,
             .minHeight = Style::controlHeight * scale},
            ui::glyph(
                {.glyph = network_display::vpnGlyph(),
                 .glyphSize = kActionGlyphSize * scale,
                 .color = colorSpecFromRole(vpn.active ? ColorRole::Primary : ColorRole::OnSurfaceVariant)}
            ),
            ui::label(
                {.text = vpn.name,
                 .font =
                     {.size = Style::fontSizeBody * scale,
                      .weight = vpn.active ? FontWeight::SemiBold : FontWeight::Normal},
                 .color = colorSpecFromRole(ColorRole::OnSurface),
                 .maxLines = 1,
                 .flexGrow = 1.0F}
            ),
            makeRowActionButton(
                vpn.active ? i18n::tr("control-center.connections.disconnect")
                           : i18n::tr("control-center.connections.connect"),
                scale, [this, vpn] {
                  if (vpn.active) {
                    m_network->deactivateVpnConnection(vpn);
                  } else {
                    m_network->activateVpnConnection(vpn);
                  }
                  PanelManager::instance().refresh();
                }
            )
        )
    );
  }
}
