#include "shell/control_center/tabs/network_tab.h"

#include "core/ui_phase.h"
#include "dbus/modem/modem_manager_service.h"
#include "dbus/network/external_ip_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/collapsible.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  // Label and wire value in one row, so the visible dropdown order and the value
  // sent to NetworkManager cannot drift apart.
  struct EapOption {
    std::string_view label;
    network_enterprise::EapMethod method;
  };

  struct Phase2Option {
    std::string_view label;
    network_enterprise::Phase2Auth auth;
  };

  constexpr std::array kEapOptions{
      EapOption{"PEAP", network_enterprise::EapMethod::Peap},
      EapOption{"TTLS", network_enterprise::EapMethod::Ttls},
  };

  // MSCHAPv2 first: it is the only inner method PEAP accepts, and PEAP is the
  // default EAP method.
  constexpr std::array kPhase2Options{
      Phase2Option{"MSCHAPv2", network_enterprise::Phase2Auth::MsChapV2},
      Phase2Option{"PAP", network_enterprise::Phase2Auth::Pap},
      Phase2Option{"MSCHAP", network_enterprise::Phase2Auth::MsChap},
      Phase2Option{"CHAP", network_enterprise::Phase2Auth::Chap},
  };

  constexpr std::size_t phase2IndexOf(network_enterprise::Phase2Auth auth) {
    for (std::size_t index = 0U; index < kPhase2Options.size(); ++index) {
      if (kPhase2Options[index].auth == auth) {
        return index;
      }
    }
    return kPhase2Options.size();
  }

  // Both dropdowns open on their first option, and PEAP accepts MSCHAPv2 only, so
  // choosing PEAP pins the inner dropdown to this row.
  constexpr std::size_t kDefaultOptionIndex = 0U;
  constexpr std::size_t kPeapPhase2Index = phase2IndexOf(network_enterprise::Phase2Auth::MsChapV2);
  static_assert(kPeapPhase2Index < kPhase2Options.size());
  static_assert(kEapOptions[kDefaultOptionIndex].method == network_enterprise::EapMethod::Peap);
  static_assert(kPeapPhase2Index == kDefaultOptionIndex);

  template <typename Options> std::vector<std::string> optionLabels(const Options& options) {
    std::vector<std::string> labels;
    labels.reserve(options.size());
    for (const auto& option : options) {
      labels.emplace_back(option.label);
    }
    return labels;
  }

  // A Select with no selection reports npos; the first option is the documented
  // default for both dropdowns.
  template <typename Options> const auto& optionAt(const Options& options, std::size_t index) {
    return index < options.size() ? options[index] : options.front();
  }

  std::string validationMessage(network_enterprise::Validation problem) {
    switch (problem) {
    case network_enterprise::Validation::MissingIdentity:
      return i18n::tr("control-center.network.error-missing-identity");
    case network_enterprise::Validation::MissingPassword:
      return i18n::tr("control-center.network.error-missing-password");
    case network_enterprise::Validation::UnsupportedPhase2:
      return i18n::tr("control-center.network.error-unsupported-phase2");
    case network_enterprise::Validation::CaCertNotAbsolute:
      return i18n::tr("control-center.network.error-ca-not-absolute");
    case network_enterprise::Validation::Ok:
      break;
    }
    return {};
  }

  std::string currentTitle(const NetworkState& s, const CellularModemInfo* modem) {
    if (s.kind == NetworkConnectivity::Wireless && s.connected && !s.ssid.empty()) {
      return s.ssid;
    }
    if (s.kind == NetworkConnectivity::Wired && s.connected) {
      return s.interfaceName.empty() ? i18n::tr("control-center.network.wired-connection") : s.interfaceName;
    }
    if (s.kind == NetworkConnectivity::Cellular && s.connected) {
      if (modem != nullptr && !modem->operatorName.empty()) {
        return modem->operatorName;
      }
      return i18n::tr("control-center.network.cellular-connection");
    }
    return i18n::tr("control-center.network.not-connected");
  }

  std::string currentDetail(const NetworkState& s, const std::string& externalIp, const CellularModemInfo* modem) {
    if (!s.connected) {
      if (s.kind == NetworkConnectivity::Cellular && modem != nullptr) {
        return cellularStateText(modem->state);
      }
      return s.wirelessEnabled ? i18n::tr("control-center.network.wifi-on")
                               : i18n::tr("control-center.network.wifi-off");
    }
    std::string out;
    const auto append = [&out](std::string_view part) {
      if (!out.empty()) {
        out += "  •  ";
      }
      out += part;
    };
    if (!s.ipv4.empty()) {
      append(s.ipv4);
    }
    if (s.kind == NetworkConnectivity::Wireless) {
      if (s.signalStrength > 0) {
        append(std::to_string(static_cast<int>(s.signalStrength)) + "%");
      }
      if (const char* band = network_display::wifiFrequencyBandLabel(s.frequencyMhz); band != nullptr) {
        append(band);
      }
    }
    if (s.kind == NetworkConnectivity::Cellular && modem != nullptr) {
      if (!out.empty()) {
        out += "  •  ";
      }
      out += std::to_string(static_cast<int>(modem->signalQuality)) + "%";
      if (const char* tech = cellularAccessTechnologyName(modem->accessTechnologies); tech[0] != '\0') {
        out += "  •  ";
        out += tech;
      }
    }
    if (!externalIp.empty()) {
      append(i18n::tr("control-center.network.external-ip", "ip", externalIp));
    }
    return out;
  }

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

  std::string percentText(std::uint8_t percent) { return std::to_string(static_cast<int>(percent)) + "%"; }

  std::string currentWifiSsid(const NetworkState& state) {
    return state.connected && state.kind == NetworkConnectivity::Wireless ? state.ssid : std::string{};
  }

  std::unique_ptr<Flex> wifiDetails(INetworkService& network, const std::string& ssid, float scale) {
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

  // Active first, then by signal band, then by name. Ordering on the raw strength —
  // as the services do — reshuffles rows on every scan update, moving the row you are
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

class AccessPointRow : public Collapsible {
public:
  AccessPointRow(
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
    auto details = wifiDetails(network, m_ap.ssid, scale);
    if (!details) {
      // Keep the action column aligned with rows that have a disclosure arrow.
      header->setPadding(0, kDisclosureWidth * scale, 0, 0);
    }
    setHeader(std::move(header));
    setBody(std::move(details));
  }

  const std::string& ssid() const noexcept { return m_ap.ssid; }

  // Refresh the values that move while a scan runs: the signal glyph and percent.
  // Everything else about the row is structural and belongs to the list key.
  // Returns true when a value actually changed, i.e. the row needs relayout.
  bool syncLiveMetrics(const AccessPointInfo& ap) {
    bool changed = false;
    if (m_signalGlyph != nullptr && m_signalGlyph->setGlyph(network_display::wifiGlyphForSignal(ap.strength))) {
      changed = true;
    }
    if (m_signalValue != nullptr && m_signalValue->setText(percentText(ap.strength))) {
      changed = true;
    }
    m_ap.strength = ap.strength;
    return changed;
  }

private:
  AccessPointInfo m_ap;
  Glyph* m_signalGlyph = nullptr;
  Label* m_signalValue = nullptr;
};

// Informational modem row: signal glyph, operator/modem name, and live status
// detail. It has no actions of its own; the section header carries the enable toggle.
class CellularRow : public Flex {
public:
  CellularRow(float scale, CellularModemInfo modem) : m_modem(std::move(modem)) {
    setDirection(FlexDirection::Horizontal);
    setAlign(FlexAlign::Center);
    setGap(Style::spaceMd * scale);
    setPadding(0, Style::spaceSm * scale);
    setMinHeight(Style::controlHeight * scale);

    addChild(
        ui::glyph({
            .out = &m_signalGlyph,
            .glyph = cellularGlyphFor(m_modem),
            .glyphSize = kActionGlyphSize * scale,
            .color = colorSpecFromRole(ColorRole::OnSurface),
        })
    );

    addChild(
        ui::label({
            .out = &m_title,
            .text = cellularTitleFor(m_modem),
            .font = {.size = Style::fontSizeBody * scale},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
        })
    );

    addChild(
        ui::label({
            .out = &m_detail,
            .text = cellularDetailFor(m_modem),
            .font = {.size = Style::fontSizeCaption * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
  }

  // Push live modem values into the row. Returns true when a value actually changed.
  bool syncLive(const CellularModemInfo& modem) {
    bool changed = false;
    if (m_signalGlyph != nullptr && m_signalGlyph->setGlyph(cellularGlyphFor(modem))) {
      changed = true;
    }
    if (m_title != nullptr && m_title->setText(cellularTitleFor(modem))) {
      changed = true;
    }
    if (m_detail != nullptr && m_detail->setText(cellularDetailFor(modem))) {
      changed = true;
    }
    m_modem = modem;
    return changed;
  }

private:
  CellularModemInfo m_modem;
  Glyph* m_signalGlyph = nullptr;
  Label* m_title = nullptr;
  Label* m_detail = nullptr;
};

NetworkTab::NetworkTab(
    INetworkService* network, NetworkSecretAgent* secrets, ExternalIpService* externalIp, ModemManagerService* modem
)
    : m_network(network), m_secrets(secrets), m_externalIpService(externalIp), m_modem(modem) {
  if (m_secrets != nullptr) {
    m_secrets->setRequestCallback([this](const NetworkSecretAgent::SecretRequest& request) {
      showPasswordPrompt(request);
      // NM may ask with the panel closed (autoconnect, a VPN's second challenge
      // after the user moved on), and the request waits until answered, so bring
      // the prompt up rather than leave it hidden. Closing the panel again leaves
      // the request pending: the panel closes on any outside click, e.g. to go and
      // look up the code being asked for, and NM gives up on its own eventually.
      PanelManager::instance().showPanel("control-center", PanelOpenRequest{.context = "network"});
    });
  }
}

NetworkTab::~NetworkTab() {
  if (m_secrets != nullptr) {
    m_secrets->setRequestCallback(nullptr);
    m_secrets->cancelSecret();
  }
}

std::unique_ptr<Flex> NetworkTab::create() {
  const float scale = contentScale();

  auto tab = ui::column({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });

  auto current = std::make_unique<Collapsible>();
  m_currentRow = current.get();
  applyExpandableRowStyle(*current, scale);
  auto header = makeExpandableRowHeader(scale);
  header->addChild(ui::glyph({.out = &m_currentIcon, .glyphSize = kActionGlyphSize * scale}));
  header->addChild(
      ui::row(
          {.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm * scale, .flexGrow = 1.0F},
          ui::label(
              {.out = &m_currentTitle,
               .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .maxLines = 1}
          ),
          ui::label(
              {.out = &m_currentDetail,
               .font = {.size = Style::fontSizeCaption * scale},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      )
  );
  auto action = makeRowActionButton(i18n::tr("control-center.connections.disconnect"), scale, [this] {
    if (m_network == nullptr || m_actionPending) {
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
  m_disconnectButton = action.get();
  header->addChild(std::move(action));
  current->setHeader(std::move(header));
  auto connected = makeCardHeaderRow(i18n::tr("control-center.connections.connected"), scale);
  m_connectedHeader = connected.get();
  auto group = makeConnectionGroup(std::move(connected), scale);
  m_currentGroup = group.get();
  group->addChild(std::move(current));
  tab->addChild(std::move(group));

  auto passwordPrompt = ui::column({
      .out = &m_passwordPrompt,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceSm * scale,
      .visible = false,
  });

  passwordPrompt->addChild(
      ui::label({
          .out = &m_passwordTitle,
          .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
          .color = colorSpecFromRole(ColorRole::OnSurface),
      })
  );

  passwordPrompt->addChild(
      ui::label({
          .out = &m_credentialError,
          .font = {.size = Style::fontSizeCaption * scale},
          .color = colorSpecFromRole(ColorRole::Error),
          .maxLines = 4,
          .visible = false,
      })
  );

  passwordPrompt->addChild(
      ui::label({
          .out = &m_passwordMessage,
          .font = {.size = Style::fontSizeCaption * scale},
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 6,
          .visible = false,
      })
  );

  auto enterpriseFields = ui::column({
      .out = &m_enterpriseFields,
      .align = FlexAlign::Stretch,
      .visible = false,
      .configure = [scale](Flex& column) { column.setGap(Style::spaceSm * scale); },
  });

  enterpriseFields->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
          ui::select({
              .out = &m_eapSelect,
              .options = optionLabels(kEapOptions),
              .selectedIndex = std::size_t{0},
              .placeholder = i18n::tr("control-center.network.eap-method"),
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeightSm * scale,
              .surfaceOpacity = panelCardOpacity(),
              .flexGrow = 1.0F,
              .onSelectionChanged =
                  [this](std::size_t index, std::string_view /*text*/) {
                    // PEAP tunnels MSCHAPv2 only. Pinning and locking the inner method
                    // beats letting the user assemble a pair that cannot authenticate
                    // and only fails later, at association time.
                    if (m_phase2Select == nullptr) {
                      return;
                    }
                    const bool pinsInnerMethod =
                        optionAt(kEapOptions, index).method == network_enterprise::EapMethod::Peap;
                    if (pinsInnerMethod) {
                      m_phase2Select->setSelectedIndexSilently(kPeapPhase2Index);
                    }
                    m_phase2Select->setEnabled(!pinsInnerMethod);
                  },
          }),
          ui::select({
              .out = &m_phase2Select,
              .options = optionLabels(kPhase2Options),
              .selectedIndex = kPeapPhase2Index,
              .placeholder = i18n::tr("control-center.network.phase2-auth"),
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeightSm * scale,
              .enabled = false,
              .surfaceOpacity = panelCardOpacity(),
              .flexGrow = 1.0F,
          })
      )
  );

  auto addCredentialField = [&](Input** out, std::string placeholder) {
    enterpriseFields->addChild(
        ui::input({
            .out = out,
            .placeholder = std::move(placeholder),
            .font = TextFont{.size = Style::fontSizeBody * scale},
            .controlHeight = Style::controlHeightSm * scale,
            .surfaceOpacity = panelCardOpacity(),
            .surfaceRole = ColorRole::SurfaceContainerHigh,
            .onSubmit = [this](const std::string&) { submitPasswordPrompt(m_passwordInput->value()); },
        })
    );
  };
  addCredentialField(&m_identityInput, i18n::tr("control-center.network.identity"));
  addCredentialField(&m_anonymousIdentityInput, i18n::tr("control-center.network.anonymous-identity"));
  addCredentialField(&m_domainMatchInput, i18n::tr("control-center.network.domain-suffix-match"));
  addCredentialField(&m_caCertInput, i18n::tr("control-center.network.ca-certificate"));

  passwordPrompt->addChild(std::move(enterpriseFields));

  passwordPrompt->addChild(
      ui::column({
          .out = &m_vpnFields,
          .align = FlexAlign::Stretch,
          .visible = false,
          .configure = [scale](Flex& column) { column.setGap(Style::spaceSm * scale); },
      })
  );
  // A prompt pending from before the panel was (re)opened needs its inputs back.
  m_vpnFieldsDirty = !m_pendingVpnFields.empty();

  auto inputRow = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
      ui::input({
          .out = &m_passwordInput,
          .placeholder = i18n::tr("control-center.network.password"),
          .font = TextFont{.size = Style::fontSizeBody * scale},
          .controlHeight = Style::controlHeightSm * scale,
          .passwordMode = true,
          .surfaceOpacity = panelCardOpacity(),
          .surfaceRole = ColorRole::SurfaceContainerHigh,
          .flexGrow = 1.0F,
          .onSubmit = [this](const std::string& value) { submitPasswordPrompt(value); },
      }),
      iconButton(
          scale, "eye",
          [this] {
            const bool revealed = !m_passwordInput->passwordRevealed();
            m_passwordInput->setPasswordRevealed(revealed);
            m_passwordRevealButton->setGlyph(revealed ? "eye-off" : "eye");
          },
          &m_passwordRevealButton
      ),
      makeRowActionButton(i18n::tr("common.actions.cancel"), scale, [this] { cancelPasswordPrompt(); }),
      makeRowActionButton(i18n::tr("control-center.connections.connect"), scale, [this] {
        submitPasswordPrompt(m_passwordInput->value());
      })
  );

  passwordPrompt->addChild(std::move(inputRow));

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
  scrollContent->addChild(std::move(passwordPrompt));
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

std::unique_ptr<Flex> NetworkTab::createHeaderActions() { return nullptr; }

void NetworkTab::setActive(bool active) {
  if (m_active == active) {
    return;
  }
  m_active = active;
  if (m_active && m_network != nullptr) {
    m_network->requestScan();
  }
  // A prompt that arrived while the tab was hidden gets focus once it is shown.
  if (m_active && m_hasPendingSecret) {
    m_focusPasswordPrompt = true;
  }
}

void NetworkTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }
  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
  syncPasswordPrompt();
  rebuildApList(renderer);
  syncApRows();
  syncCellularRows();
  syncCurrentConnection();
  m_rootLayout->layout(renderer);
}

void NetworkTab::doUpdate(Renderer& renderer) {
  syncPasswordPrompt();
  rebuildApList(renderer);
  focusPendingPasswordPrompt();
  // A signal percent's text changes its width, so the list has to be laid out again.
  bool listChanged = syncApRows();
  listChanged = syncCellularRows() || listChanged;
  if (listChanged && m_list != nullptr) {
    m_list->layout(renderer);
  }
  syncCurrentConnection();
}

void NetworkTab::onClose() {
  m_rootLayout = nullptr;
  m_currentIcon = nullptr;
  m_currentSsid.clear();
  m_currentTitle = nullptr;
  m_currentDetail = nullptr;
  m_passwordPrompt = nullptr;
  m_passwordTitle = nullptr;
  m_passwordInput = nullptr;
  m_passwordRevealButton = nullptr;
  m_enterpriseFields = nullptr;
  m_eapSelect = nullptr;
  m_phase2Select = nullptr;
  m_identityInput = nullptr;
  m_anonymousIdentityInput = nullptr;
  m_caCertInput = nullptr;
  m_domainMatchInput = nullptr;
  m_credentialError = nullptr;
  m_passwordMessage = nullptr;
  m_vpnFields = nullptr;
  m_vpnInputs.clear();
  m_listScroll = nullptr;
  m_list = nullptr;
  m_radio = {};
  m_currentGroup = nullptr;
  m_connectedHeader = nullptr;
  m_currentRow = nullptr;
  m_disconnectButton = nullptr;
  m_cellularToggle = nullptr;
  m_cellularRows.clear();
  m_cellularTogglePending = false;
  m_cellularTogglePendingTimer.stop();
  m_apRows.clear();
  m_lastStructureKey.clear();
  m_lastListWidth = -1.0F;
  m_pendingAccessPoint.reset();
  m_active = false;
  m_actionPending = false;
  m_actionPendingTimer.stop();
  m_wifiTogglePending = false;
  m_wifiToggleWriteComplete = false;
  m_wifiToggleTargetObserved = false;
  ++m_wifiToggleRequestGeneration;
}

void NetworkTab::syncPasswordPrompt() {
  if (m_hasPendingSecret
      && !m_pendingAccessPoint.has_value()
      && m_secrets != nullptr
      && !m_secrets->hasPendingRequest()) {
    clearPasswordPrompt();
  }
  if (m_passwordPrompt == nullptr) {
    return;
  }
  if (m_vpnFieldsDirty) {
    rebuildVpnFields();
  }
  m_passwordPrompt->setVisible(m_hasPendingSecret);
  if (m_enterpriseFields != nullptr) {
    m_enterpriseFields->setVisible(m_hasPendingSecret && m_pendingEnterprise);
  }
  if (m_vpnFields != nullptr) {
    m_vpnFields->setVisible(m_hasPendingSecret && m_pendingVpn);
  }
  // A VPN's fields replace the shared password input; the buttons beside it stay.
  if (m_passwordInput != nullptr) {
    m_passwordInput->setVisible(!m_pendingVpn);
  }
  if (m_passwordRevealButton != nullptr) {
    m_passwordRevealButton->setVisible(!m_pendingVpn);
  }
  if (m_passwordMessage != nullptr) {
    m_passwordMessage->setText(m_pendingMessage);
    m_passwordMessage->setVisible(m_hasPendingSecret && !m_pendingMessage.empty());
  }
  if (m_hasPendingSecret && m_passwordTitle != nullptr) {
    if (m_pendingSsid.empty()) {
      m_passwordTitle->setText(i18n::tr("control-center.network.password-prompt"));
    } else if (m_pendingEnterprise || m_pendingVpn) {
      m_passwordTitle->setText(i18n::tr("control-center.network.enterprise-prompt-for", "ssid", m_pendingSsid));
    } else {
      m_passwordTitle->setText(i18n::tr("control-center.network.password-prompt-for", "ssid", m_pendingSsid));
    }
  }
}

void NetworkTab::rebuildVpnFields() {
  if (m_vpnFields == nullptr) {
    return;
  }
  m_vpnFieldsDirty = false;
  m_vpnInputs.clear();
  while (!m_vpnFields->children().empty()) {
    m_vpnFields->removeChild(m_vpnFields->children().front().get());
  }
  for (const auto& field : m_pendingVpnFields) {
    Input* input = nullptr;
    m_vpnFields->addChild(
        ui::input({
            .out = &input,
            .value = field.value,
            .placeholder = field.label,
            .font = TextFont{.size = scaled(Style::fontSizeBody)},
            .controlHeight = scaled(Style::controlHeightSm),
            .passwordMode = field.secret && !field.echo,
            .surfaceOpacity = panelCardOpacity(),
            .surfaceRole = ColorRole::SurfaceContainerHigh,
            .onSubmit = [this](const std::string& /*value*/) { submitPasswordPrompt({}); },
        })
    );
    m_vpnInputs.push_back(input);
  }
}

void NetworkTab::focusPendingPasswordPrompt() {
  if (!std::exchange(m_focusPasswordPrompt, false) || !m_hasPendingSecret) {
    return;
  }
  // The enterprise form starts with the identity; a VPN with its first field; a
  // plain prompt only has the password.
  Input* target = m_pendingEnterprise ? m_identityInput : m_passwordInput;
  if (m_pendingVpn) {
    target = m_vpnInputs.empty() ? nullptr : m_vpnInputs.front();
  }
  if (target != nullptr) {
    if (m_passwordPrompt->parent() == m_listScroll->content()) {
      m_listScroll->requestScrollIntoView(m_passwordPrompt);
    }
    PanelManager::instance().focusArea(target->inputArea());
  }
}

void NetworkTab::setCredentialError(const std::string& message) {
  if (m_credentialError == nullptr) {
    return;
  }
  m_credentialError->setText(message);
  m_credentialError->setVisible(!message.empty());
  if (!message.empty()) {
    m_listScroll->requestScrollIntoView(m_credentialError);
  }
  PanelManager::instance().requestLayout();
}

network_enterprise::EnterpriseCredentials NetworkTab::collectEnterpriseCredentials(const std::string& password) const {
  const auto selectedIndexOf = [](const Select* select) -> std::size_t {
    return select != nullptr ? select->selectedIndex() : kDefaultOptionIndex;
  };
  const auto valueOf = [](const Input* input) -> std::string {
    return input != nullptr ? input->value() : std::string{};
  };

  network_enterprise::EnterpriseCredentials credentials;
  credentials.eap = optionAt(kEapOptions, selectedIndexOf(m_eapSelect)).method;
  credentials.phase2 = optionAt(kPhase2Options, selectedIndexOf(m_phase2Select)).auth;
  credentials.identity = valueOf(m_identityInput);
  credentials.anonymousIdentity = valueOf(m_anonymousIdentityInput);
  credentials.password = password;
  credentials.caCertPath = valueOf(m_caCertInput);
  credentials.domainSuffixMatch = valueOf(m_domainMatchInput);
  return credentials;
}

std::string NetworkTab::enterpriseBlockReason(const AccessPointInfo& ap) const {
  if (m_network == nullptr || !m_network->supportsEnterprise()) {
    return i18n::tr("control-center.network.error-enterprise-unsupported");
  }
  if (!network_enterprise::passwordAuthUsable(ap.keyManagement)) {
    return i18n::tr("control-center.network.error-certificate-required");
  }
  return {};
}

void NetworkTab::showPasswordPrompt(const NetworkSecretAgent::SecretRequest& request) {
  // A form the user is filling outranks NM's own secret request: letting it
  // through would replace the prompt mid-typing and discard what has been entered.
  // Decline instead, so NM stops waiting rather than blocking on a prompt that
  // will never be answered.
  if (m_hasPendingSecret && m_pendingAccessPoint.has_value()) {
    if (m_secrets != nullptr) {
      m_secrets->cancelSecret();
    }
    return;
  }

  clearPasswordPrompt();
  m_hasPendingSecret = true;
  m_pendingSsid = request.isVpn() ? request.connectionName : request.ssid;
  // NM is asking for one secret against a profile it already holds, so only the
  // password is missing; the rest of the 802.1X form would have nothing to fill.
  m_pendingEnterprise = false;
  m_pendingVpn = request.isVpn();
  m_pendingMessage = request.message;
  m_pendingVpnFields = request.fields;
  m_vpnFieldsDirty = true;
  m_focusPasswordPrompt = m_active;
  PanelManager::instance().requestLayout();
}

void NetworkTab::showPasswordPrompt(const AccessPointInfo& ap) {
  clearPasswordPrompt();
  m_hasPendingSecret = true;
  m_pendingSsid = ap.ssid;
  m_pendingAccessPoint = ap;
  m_pendingEnterprise = ap.isEnterprise();
  m_focusPasswordPrompt = m_active;
  if (m_pendingEnterprise) {
    // Say up front when this network cannot be joined with a password, rather
    // than after the user has filled in the whole form.
    setCredentialError(enterpriseBlockReason(ap));
  }
  PanelManager::instance().requestLayout();
}

void NetworkTab::submitPasswordPrompt(const std::string& value) {
  if (m_pendingAccessPoint.has_value() && m_pendingEnterprise) {
    if (m_network == nullptr) {
      return;
    }
    // Every rejection below leaves the form open with a reason showing, so the
    // user can fix the field rather than watch the prompt close and nothing happen.
    if (const auto blocked = enterpriseBlockReason(*m_pendingAccessPoint); !blocked.empty()) {
      setCredentialError(blocked);
      PanelManager::instance().refresh();
      return;
    }
    const auto credentials = collectEnterpriseCredentials(value);
    const auto problem = network_enterprise::validate(credentials);
    if (problem != network_enterprise::Validation::Ok) {
      setCredentialError(validationMessage(problem));
      PanelManager::instance().refresh();
      return;
    }
    m_network->activateEnterpriseAccessPoint(*m_pendingAccessPoint, credentials);
  } else if (m_pendingAccessPoint.has_value()) {
    if (value.empty()) {
      return;
    }
    if (m_network != nullptr) {
      m_network->activateAccessPoint(*m_pendingAccessPoint, value);
    }
  } else if (m_pendingVpn) {
    if (m_secrets != nullptr) {
      std::map<std::string, std::string> values;
      for (std::size_t i = 0; i < m_pendingVpnFields.size() && i < m_vpnInputs.size(); ++i) {
        values.emplace(m_pendingVpnFields[i].key, m_vpnInputs[i]->value());
      }
      m_secrets->submitSecrets(values);
    }
  } else if (m_secrets != nullptr) {
    m_secrets->submitSecret(value);
  }
  clearPasswordPrompt();
  PanelManager::instance().refresh();
}

void NetworkTab::cancelPasswordPrompt() {
  if (!m_pendingAccessPoint.has_value() && m_secrets != nullptr) {
    m_secrets->cancelSecret();
  }
  clearPasswordPrompt();
  PanelManager::instance().refresh();
}

void NetworkTab::clearPasswordPrompt() {
  m_hasPendingSecret = false;
  m_pendingEnterprise = false;
  m_pendingSsid.clear();
  m_pendingAccessPoint.reset();
  m_pendingVpn = false;
  m_pendingMessage.clear();
  m_pendingVpnFields.clear();
  for (Input* input : m_vpnInputs) {
    input->setValue("");
  }
  m_vpnFieldsDirty = !m_vpnInputs.empty();
  if (m_passwordInput != nullptr) {
    m_passwordInput->setValue("");
    m_passwordInput->setPasswordRevealed(false);
  }
  if (m_passwordRevealButton != nullptr) {
    m_passwordRevealButton->setGlyph("eye");
  }
  for (Input* input : {m_identityInput, m_anonymousIdentityInput, m_caCertInput, m_domainMatchInput}) {
    if (input != nullptr) {
      input->setValue("");
    }
  }
  if (m_eapSelect != nullptr) {
    m_eapSelect->setSelectedIndexSilently(kDefaultOptionIndex);
  }
  if (m_phase2Select != nullptr) {
    m_phase2Select->setSelectedIndexSilently(kPeapPhase2Index);
    m_phase2Select->setEnabled(false); // PEAP is the default, and it pins MSCHAPv2.
  }
  setCredentialError({});
}

bool NetworkTab::networkAvailable() const noexcept { return m_network != nullptr && m_network->available(); }

void NetworkTab::syncCurrentConnection() {
  if (!m_currentRow) {
    return;
  }
  const bool available = networkAvailable();
  m_currentGroup->setVisible(available);
  if (!available) {
    return;
  }
  const NetworkState& s = m_network->state();
  m_connectedHeader->setVisible(s.connected);
  m_currentIcon->setGlyph(network_display::glyphForState(s));
  m_currentIcon->setColor(colorSpecFromRole(s.connected ? ColorRole::Primary : ColorRole::OnSurfaceVariant));
  if (m_actionPending) {
    const bool flipped = s.connected != m_actionPendingConnected;
    const bool timedOut = std::chrono::steady_clock::now() - m_actionPendingSince > kActionPendingTimeout;
    if (flipped || timedOut) {
      m_actionPending = false;
      m_actionPendingTimer.stop();
    }
  }
  if (m_wifiTogglePending) {
    if (s.wirelessEnabled == m_wifiToggleTarget) {
      m_wifiToggleTargetObserved = true;
    }
    if (m_wifiToggleWriteComplete && m_wifiToggleTargetObserved) {
      m_wifiTogglePending = false;
      m_wifiToggleWriteComplete = false;
      m_wifiToggleTargetObserved = false;
    }
  }
  static const std::string kNoExternalIp;
  const std::string& externalIp = m_externalIpService != nullptr ? m_externalIpService->externalIp() : kNoExternalIp;
  const CellularModemInfo* modem = m_modem != nullptr ? m_modem->primaryModem() : nullptr;
  m_currentTitle->setText(currentTitle(s, modem));
  m_currentDetail->setText(currentDetail(s, externalIp, modem));
  if (m_disconnectButton != nullptr) {
    const bool canReconnectWired = !s.connected && m_network->canActivateWiredConnection();
    m_disconnectButton->setVisible(s.connected || canReconnectWired || m_actionPending);
    m_disconnectButton->setText(
        s.connected ? i18n::tr("control-center.connections.disconnect") : i18n::tr("control-center.connections.connect")
    );
    m_disconnectButton->setEnabled(!m_actionPending);
  }
  m_radio.sync(m_wifiTogglePending ? m_wifiToggleTarget : s.wirelessEnabled, !m_wifiTogglePending, s.scanning);
}

void NetworkTab::beginPendingAction(bool wasConnected) {
  m_actionPending = true;
  m_actionPendingConnected = wasConnected;
  m_actionPendingSince = std::chrono::steady_clock::now();
  m_actionPendingTimer.start(kActionPendingTimeout + std::chrono::milliseconds(50), [] {
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
  if (m_disconnectButton != nullptr) {
    m_disconnectButton->setEnabled(false);
  }
}

void NetworkTab::requestWirelessEnabled(bool enabled) {
  m_wifiTogglePending = true;
  m_wifiToggleTarget = enabled;
  m_wifiToggleWriteComplete = false;
  m_wifiToggleTargetObserved = false;
  const std::uint64_t generation = ++m_wifiToggleRequestGeneration;
  m_radio.sync(enabled, false, false);
  if (m_network == nullptr) {
    handleWirelessEnabledCompletion(generation, false);
    return;
  }
  m_network->setWirelessEnabled(enabled, [this, generation](bool success) {
    handleWirelessEnabledCompletion(generation, success);
  });
}

void NetworkTab::handleWirelessEnabledCompletion(std::uint64_t generation, bool success) {
  if (!m_wifiTogglePending || generation != m_wifiToggleRequestGeneration) {
    return;
  }
  m_wifiToggleWriteComplete = success;
  if (!success) {
    m_wifiTogglePending = false;
    m_wifiToggleTargetObserved = false;
  }
  PanelManager::instance().requestUpdateOnly();
  PanelManager::instance().requestRedraw();
}

// Identity of the built list: which rows exist, in which order, which controls
// each carries, and how each activates. The signal strength is absent by design —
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
  key += m_vpnVisible ? '1' : '0';
  key += "\nwifi:";
  key += wirelessEnabled ? '1' : '0';
  if (m_network != nullptr) {
    key += m_network->state().connected ? "\nconnected" : "\noffline";
    key += "\nactive:" + currentWifiSsid(m_network->state());
  }
  if (m_hasPendingSecret && !m_pendingVpn) {
    key += "\nprompt:" + m_pendingSsid;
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

  if (m_currentRow->expanded() && !m_currentSsid.empty()) {
    expandedSsids.insert(m_currentSsid);
  }

  m_radio = {};
  m_cellularToggle = nullptr;
  m_cellularRows.clear();
  m_apRows.clear();

  // Keep the same inputs and focus when a scan reorders the rows. Park the form
  // outside the rebuilt list until we find its network again.
  auto* content = m_listScroll->content();
  if (m_passwordPrompt->parent() != content) {
    content->insertChildAt(0, m_passwordPrompt->parent()->removeChild(m_passwordPrompt));
  }
  m_passwordTitle->setVisible(true);
  while (!m_list->children().empty()) {
    m_list->removeChild(m_list->children().back().get());
  }

  m_currentSsid = networkAvailable() ? currentWifiSsid(m_network->state()) : std::string{};
  auto details = m_currentSsid.empty() ? nullptr : wifiDetails(*m_network, m_currentSsid, scale);
  m_currentRow->setExpandedImmediate(details && expandedSsids.contains(m_currentSsid));
  m_currentRow->setBody(std::move(details));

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
  auto& wifi = section(
      i18n::tr("control-center.network.wifi"),
      m_radio.create(
          scale, state.wirelessEnabled, [this](bool enabled) { requestWirelessEnabled(enabled); },
          [this] { m_network->requestScan(); }
      )
  );

  if (aps.empty()) {
    // When offline the connection summary already reports whether Wi-Fi is off.
    std::string emptyText;
    if (state.wirelessEnabled && m_currentSsid.empty()) {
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
      if (!m_currentSsid.empty() && ap.ssid == m_currentSsid) {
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
        const bool prompting = m_hasPendingSecret
            && !m_pendingVpn
            && !m_pendingSsid.empty()
            && ap.ssid == m_pendingSsid
            && m_passwordPrompt->parent() == content;
        auto row = std::make_unique<AccessPointRow>(
            scale, ap, *m_network, prompting,
            [this](const AccessPointInfo& clicked) {
              if (clicked.active || m_network == nullptr) {
                return;
              }
              if (clicked.requiresCredentials() && !m_network->hasSavedConnection(clicked.ssid)) {
                showPasswordPrompt(clicked);
                PanelManager::instance().refresh();
                return;
              }
              m_network->activateAccessPoint(clicked);
            },
            [this] {
              if (m_network == nullptr || m_actionPending) {
                return;
              }
              m_network->disconnect();
              beginPendingAction(true);
              PanelManager::instance().refresh();
            }
        );
        row->setExpandedImmediate(expandedSsids.contains(ap.ssid));
        m_apRows.emplace(row->ssid(), row.get());
        if (prompting) {
          m_passwordTitle->setVisible(false);
          auto form = makeExpandableRowBody(scale);
          form->addChild(content->removeChild(m_passwordPrompt));
          auto selected = ui::column({.align = FlexAlign::Stretch}, std::move(row), std::move(form));
          if (m_focusPasswordPrompt) {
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
    auto& vpnGroup = section(
        i18n::tr("control-center.network.vpns"),
        ui::toggle({
            .checkedImmediate = m_vpnVisible,
            .toggleSize = ToggleSize::Medium,
            .scale = scale,
            .onChange = [this, vpns](bool checked) {
              if (!checked && m_network != nullptr) {
                for (const auto& vpn : vpns) {
                  if (vpn.active) {
                    m_network->deactivateVpnConnection(vpn);
                  }
                }
              }
              m_vpnVisible = checked;
              PanelManager::instance().refresh();
            },
        })
    );

    if (m_vpnVisible) {
      for (const auto& vpn : vpns) {
        vpnGroup.addChild(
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
  }

  if (m_modem != nullptr && !m_modem->modems().empty()) {
    auto& cellular = section(
        i18n::tr("control-center.network.cellular"),
        ui::toggle({
            .out = &m_cellularToggle,
            .checkedImmediate = cellularToggleDisplayChecked(),
            .toggleSize = ToggleSize::Medium,
            .scale = scale,
            .onChange = [this](bool checked) { requestCellularEnabled(checked); },
        })
    );

    for (const auto& modem : m_modem->modems()) {
      auto row = std::make_unique<CellularRow>(scale, modem);
      m_cellularRows.push_back(row.get());
      cellular.addChild(std::move(row));
    }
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

bool NetworkTab::syncCellularRows() {
  if (m_modem == nullptr) {
    return false;
  }
  if (m_cellularTogglePending) {
    // Bringing mobile data up walks Enabling -> Searching -> Registered ->
    // Connecting, so the requested position is held instead of snapping back
    // while the modem works. Give up once it lands or the request times out.
    const bool reached = cellularToggleChecked() == m_cellularToggleTarget;
    const bool timedOut = std::chrono::steady_clock::now() - m_cellularTogglePendingSince > kCellularPendingTimeout;
    if (reached || timedOut) {
      m_cellularTogglePending = false;
      m_cellularTogglePendingTimer.stop();
    }
  }
  const auto& modems = m_modem->modems();
  bool changed = false;
  const std::size_t count = std::min(m_cellularRows.size(), modems.size());
  for (std::size_t i = 0; i < count; ++i) {
    if (m_cellularRows[i] != nullptr && m_cellularRows[i]->syncLive(modems[i])) {
      changed = true;
    }
  }
  if (m_cellularToggle != nullptr) {
    m_cellularToggle->setChecked(cellularToggleDisplayChecked());
  }
  return changed;
}

bool NetworkTab::cellularToggleChecked() const {
  if (m_network != nullptr && m_network->canActivateCellularConnection()) {
    return m_network->state().cellularActive;
  }
  if (m_modem != nullptr) {
    return std::ranges::any_of(m_modem->modems(), [](const CellularModemInfo& modem) { return modem.enabled(); });
  }
  return false;
}

// The requested position while a toggle request is in flight, the observed one
// otherwise.
bool NetworkTab::cellularToggleDisplayChecked() const {
  return m_cellularTogglePending ? m_cellularToggleTarget : cellularToggleChecked();
}

void NetworkTab::requestCellularEnabled(bool enabled) {
  const bool nmCellular = m_network != nullptr && m_network->canActivateCellularConnection();
  if (enabled) {
    // GNOME parity: powering the modem is a prerequisite; the gsm connection is
    // what actually brings up mobile data.
    if (m_modem != nullptr) {
      m_modem->setAllModemsEnabled(true);
    }
    if (nmCellular) {
      m_network->activateCellularConnection();
    }
  } else {
    // Data off while the modem stays registered, like GNOME's mobile-data
    // switch. Without an NM gsm profile there is only modem power to cut.
    if (nmCellular) {
      m_network->deactivateCellularConnection();
    } else if (m_modem != nullptr) {
      m_modem->setAllModemsEnabled(false);
    }
  }
  m_cellularTogglePending = true;
  m_cellularToggleTarget = enabled;
  m_cellularTogglePendingSince = std::chrono::steady_clock::now();
  // Nothing else wakes the panel if the request never changes any state.
  m_cellularTogglePendingTimer.start(kCellularPendingTimeout + std::chrono::milliseconds(50), [] {
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
}

void NetworkTab::onPanelCardOpacityChanged(float opacity) {
  for (auto* input : {m_passwordInput, m_identityInput, m_anonymousIdentityInput, m_domainMatchInput, m_caCertInput}) {
    if (input) {
      input->setSurfaceOpacity(opacity);
    }
  }
  for (auto* select : {m_eapSelect, m_phase2Select}) {
    if (select) {
      select->setSurfaceOpacity(opacity);
    }
  }
  for (Input* input : m_vpnInputs) {
    input->setSurfaceOpacity(opacity);
  }
}
