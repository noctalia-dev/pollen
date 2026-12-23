#include "shell/control_center/tabs/network/cellular_section.h"

#include "dbus/modem/modem_manager_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

using namespace control_center;

namespace {

  constexpr auto kPendingTimeout = std::chrono::seconds(25);

  const char* cellularGlyphFor(const CellularModemInfo& modem) {
    return modem.enabled() ? network_display::cellularGlyphForSignal(modem.signalQuality)
                           : network_display::cellularOffGlyph();
  }

  std::string cellularTitleFor(const CellularModemInfo& modem) {
    if (!modem.operatorName.empty()) {
      return modem.operatorName;
    }
    if (!modem.name.empty()) {
      return modem.name;
    }
    return i18n::tr("control-center.network.cellular");
  }

  std::string cellularDetailFor(const CellularModemInfo& modem) {
    std::string out = cellularStateText(modem.state);
    if (modem.enabled()) {
      if (const char* tech = cellularAccessTechnologyName(modem.accessTechnologies); tech[0] != '\0') {
        out += "  •  ";
        out += tech;
      }
      out += "  •  " + std::to_string(static_cast<int>(modem.signalQuality)) + "%";
    }
    return out;
  }

} // namespace

// Informational modem row: signal glyph, operator/modem name, and live status
// detail. It has no actions of its own; the section header carries the enable toggle.
class CellularRow : public Flex {
public:
  CellularRow(float scale, const CellularModemInfo& modem) {
    setDirection(FlexDirection::Horizontal);
    setAlign(FlexAlign::Center);
    setGap(Style::spaceMd * scale);
    setPadding(0, Style::spaceSm * scale);
    setMinHeight(Style::controlHeight * scale);

    addChild(
        ui::glyph({
            .out = &m_signalGlyph,
            .glyph = cellularGlyphFor(modem),
            .glyphSize = kActionGlyphSize * scale,
            .color = colorSpecFromRole(ColorRole::OnSurface),
        })
    );

    addChild(
        ui::label({
            .out = &m_title,
            .text = cellularTitleFor(modem),
            .font = {.size = Style::fontSizeBody * scale},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
        })
    );

    addChild(
        ui::label({
            .out = &m_detail,
            .text = cellularDetailFor(modem),
            .font = {.size = Style::fontSizeCaption * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
  }

  // Push live modem values into the row. Returns true when a value actually changed.
  bool syncLive(const CellularModemInfo& modem) {
    bool changed = m_signalGlyph->setGlyph(cellularGlyphFor(modem));
    changed = m_title->setText(cellularTitleFor(modem)) || changed;
    changed = m_detail->setText(cellularDetailFor(modem)) || changed;
    return changed;
  }

private:
  Glyph* m_signalGlyph = nullptr;
  Label* m_title = nullptr;
  Label* m_detail = nullptr;
};

std::unique_ptr<Node> CellularSection::createSwitch(float scale) {
  return ui::toggle({
      .out = &m_switch,
      .checkedImmediate = displayEnabled(),
      .toggleSize = ToggleSize::Medium,
      .scale = scale,
      .onChange = [this](bool checked) { requestEnabled(checked); },
  });
}

void CellularSection::addRows(Flex& group, float scale) {
  for (const auto& modem : m_modem->modems()) {
    auto row = std::make_unique<CellularRow>(scale, modem);
    m_rows.push_back(row.get());
    group.addChild(std::move(row));
  }
}

void CellularSection::dropNodes() {
  m_switch = nullptr;
  m_rows.clear();
}

void CellularSection::reset() {
  dropNodes();
  m_pending = false;
  m_pendingTimer.stop();
}

bool CellularSection::sync() {
  if (m_modem == nullptr) {
    return false;
  }
  if (m_pending) {
    // Bringing mobile data up walks Enabling -> Searching -> Registered ->
    // Connecting, so the requested position is held instead of snapping back
    // while the modem works. Give up once it lands or the request times out.
    const bool reached = enabled() == m_target;
    const bool timedOut = std::chrono::steady_clock::now() - m_pendingSince > kPendingTimeout;
    if (reached || timedOut) {
      m_pending = false;
      m_pendingTimer.stop();
    }
  }
  const auto& modems = m_modem->modems();
  bool changed = false;
  const std::size_t count = std::min(m_rows.size(), modems.size());
  for (std::size_t i = 0; i < count; ++i) {
    if (m_rows[i]->syncLive(modems[i])) {
      changed = true;
    }
  }
  if (m_switch != nullptr) {
    m_switch->setChecked(displayEnabled());
  }
  return changed;
}

bool CellularSection::enabled() const {
  if (m_network->canActivateCellularConnection()) {
    return m_network->state().cellularActive;
  }
  return std::ranges::any_of(m_modem->modems(), [](const CellularModemInfo& modem) { return modem.enabled(); });
}

bool CellularSection::displayEnabled() const { return m_pending ? m_target : enabled(); }

void CellularSection::requestEnabled(bool enabled) {
  const bool nmCellular = m_network->canActivateCellularConnection();
  if (enabled) {
    // GNOME parity: powering the modem is a prerequisite; the gsm connection is
    // what actually brings up mobile data.
    m_modem->setAllModemsEnabled(true);
    if (nmCellular) {
      m_network->activateCellularConnection();
    }
  } else {
    // Data off while the modem stays registered, like GNOME's mobile-data
    // switch. Without an NM gsm profile there is only modem power to cut.
    if (nmCellular) {
      m_network->deactivateCellularConnection();
    } else {
      m_modem->setAllModemsEnabled(false);
    }
  }
  m_pending = true;
  m_target = enabled;
  m_pendingSince = std::chrono::steady_clock::now();
  // Nothing else wakes the panel if the request never changes any state.
  m_pendingTimer.start(kPendingTimeout + std::chrono::milliseconds(50), [] {
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
}
