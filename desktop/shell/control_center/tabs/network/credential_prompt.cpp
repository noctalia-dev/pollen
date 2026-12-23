#include "shell/control_center/tabs/network/credential_prompt.h"

#include "dbus/network/inetwork_service.h"
#include "i18n/i18n.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <array>
#include <cstddef>
#include <map>
#include <string_view>
#include <utility>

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

} // namespace

NetworkCredentialPrompt::NetworkCredentialPrompt(INetworkService* network, NetworkSecretAgent* secrets)
    : m_network(network), m_secrets(secrets) {
  if (m_secrets != nullptr) {
    m_secrets->setRequestCallback([this](const NetworkSecretAgent::SecretRequest& request) {
      show(request);
      // NM may ask with the panel closed (autoconnect, a VPN's second challenge
      // after the user moved on), and the request waits until answered, so bring
      // the prompt up rather than leave it hidden. Closing the panel again leaves
      // the request pending: the panel closes on any outside click, e.g. to go and
      // look up the code being asked for, and NM gives up on its own eventually.
      PanelManager::instance().showPanel("control-center", PanelOpenRequest{.context = "network"});
    });
  }
}

NetworkCredentialPrompt::~NetworkCredentialPrompt() {
  if (m_secrets != nullptr) {
    m_secrets->setRequestCallback(nullptr);
    m_secrets->cancelSecret();
  }
}

std::unique_ptr<Flex> NetworkCredentialPrompt::create(ScrollView& scroll, float scale) {
  m_scroll = &scroll;
  m_scale = scale;

  auto form = ui::column({
      .out = &m_form,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceSm * scale,
      .visible = false,
  });

  form->addChild(
      ui::label({
          .out = &m_title,
          .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
          .color = colorSpecFromRole(ColorRole::OnSurface),
      })
  );

  form->addChild(
      ui::label({
          .out = &m_error,
          .font = {.size = Style::fontSizeCaption * scale},
          .color = colorSpecFromRole(ColorRole::Error),
          .maxLines = 4,
          .visible = false,
      })
  );

  form->addChild(
      ui::label({
          .out = &m_message,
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
              .surfaceOpacity = m_surfaceOpacity,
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
              .surfaceOpacity = m_surfaceOpacity,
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
            .surfaceOpacity = m_surfaceOpacity,
            .surfaceRole = ColorRole::SurfaceContainerHigh,
            .onSubmit = [this](const std::string&) { submit(m_passwordInput->value()); },
        })
    );
  };
  addCredentialField(&m_identityInput, i18n::tr("control-center.network.identity"));
  addCredentialField(&m_anonymousIdentityInput, i18n::tr("control-center.network.anonymous-identity"));
  addCredentialField(&m_domainMatchInput, i18n::tr("control-center.network.domain-suffix-match"));
  addCredentialField(&m_caCertInput, i18n::tr("control-center.network.ca-certificate"));

  form->addChild(std::move(enterpriseFields));

  form->addChild(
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
          .surfaceOpacity = m_surfaceOpacity,
          .surfaceRole = ColorRole::SurfaceContainerHigh,
          .flexGrow = 1.0F,
          .onSubmit = [this](const std::string& value) { submit(value); },
      }),
      iconButton(
          scale, "eye",
          [this] {
            const bool revealed = !m_passwordInput->passwordRevealed();
            m_passwordInput->setPasswordRevealed(revealed);
            m_revealButton->setGlyph(revealed ? "eye-off" : "eye");
          },
          &m_revealButton
      ),
      makeRowActionButton(i18n::tr("common.actions.cancel"), scale, [this] { cancel(); }),
      makeRowActionButton(i18n::tr("control-center.connections.connect"), scale, [this] {
        submit(m_passwordInput->value());
      })
  );

  form->addChild(std::move(inputRow));
  return form;
}

void NetworkCredentialPrompt::sync() {
  if (m_pending && !m_pendingAccessPoint.has_value() && m_secrets != nullptr && !m_secrets->hasPendingRequest()) {
    clear();
  }
  if (m_form == nullptr) {
    return;
  }
  if (m_vpnFieldsDirty) {
    rebuildVpnFields();
  }
  m_form->setVisible(m_pending);
  m_enterpriseFields->setVisible(m_pending && m_pendingEnterprise);
  m_vpnFields->setVisible(m_pending && m_pendingVpn);
  // A VPN's fields replace the shared password input; the buttons beside it stay.
  m_passwordInput->setVisible(!m_pendingVpn);
  m_revealButton->setVisible(!m_pendingVpn);
  m_message->setText(m_pendingMessage);
  m_message->setVisible(m_pending && !m_pendingMessage.empty());
  if (m_pending) {
    if (m_pendingSsid.empty()) {
      m_title->setText(i18n::tr("control-center.network.password-prompt"));
    } else if (m_pendingEnterprise || m_pendingVpn) {
      m_title->setText(i18n::tr("control-center.network.enterprise-prompt-for", "ssid", m_pendingSsid));
    } else {
      m_title->setText(i18n::tr("control-center.network.password-prompt-for", "ssid", m_pendingSsid));
    }
  }
}

void NetworkCredentialPrompt::rebuildVpnFields() {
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
            .font = TextFont{.size = Style::fontSizeBody * m_scale},
            .controlHeight = Style::controlHeightSm * m_scale,
            .passwordMode = field.secret && !field.echo,
            .surfaceOpacity = m_surfaceOpacity,
            .surfaceRole = ColorRole::SurfaceContainerHigh,
            .onSubmit = [this](const std::string& /*value*/) { submit({}); },
        })
    );
    m_vpnInputs.push_back(input);
  }
}

void NetworkCredentialPrompt::focusPending() {
  if (!std::exchange(m_focus, false) || !m_pending) {
    return;
  }
  // The enterprise form starts with the identity; a VPN with its first field; a
  // plain prompt only has the password.
  Input* target = m_pendingEnterprise ? m_identityInput : m_passwordInput;
  if (m_pendingVpn) {
    target = m_vpnInputs.empty() ? nullptr : m_vpnInputs.front();
  }
  if (target != nullptr) {
    if (m_form->parent() == m_scroll->content()) {
      m_scroll->requestScrollIntoView(m_form);
    }
    PanelManager::instance().focusArea(target->inputArea());
  }
}

void NetworkCredentialPrompt::setError(const std::string& message) {
  m_error->setText(message);
  m_error->setVisible(!message.empty());
  if (!message.empty()) {
    m_scroll->requestScrollIntoView(m_error);
  }
  PanelManager::instance().requestLayout();
}

network_enterprise::EnterpriseCredentials
NetworkCredentialPrompt::collectEnterpriseCredentials(const std::string& password) const {
  network_enterprise::EnterpriseCredentials credentials;
  credentials.eap = optionAt(kEapOptions, m_eapSelect->selectedIndex()).method;
  credentials.phase2 = optionAt(kPhase2Options, m_phase2Select->selectedIndex()).auth;
  credentials.identity = m_identityInput->value();
  credentials.anonymousIdentity = m_anonymousIdentityInput->value();
  credentials.password = password;
  credentials.caCertPath = m_caCertInput->value();
  credentials.domainSuffixMatch = m_domainMatchInput->value();
  return credentials;
}

std::string NetworkCredentialPrompt::enterpriseBlockReason(const AccessPointInfo& ap) const {
  if (!m_network->supportsEnterprise()) {
    return i18n::tr("control-center.network.error-enterprise-unsupported");
  }
  if (!network_enterprise::passwordAuthUsable(ap.keyManagement)) {
    return i18n::tr("control-center.network.error-certificate-required");
  }
  return {};
}

void NetworkCredentialPrompt::show(const NetworkSecretAgent::SecretRequest& request) {
  // A form the user is filling outranks NM's own secret request: letting it
  // through would replace the prompt mid-typing and discard what has been entered.
  // Decline instead, so NM stops waiting rather than blocking on a prompt that
  // will never be answered.
  if (m_pending && m_pendingAccessPoint.has_value()) {
    if (m_secrets != nullptr) {
      m_secrets->cancelSecret();
    }
    return;
  }

  clear();
  m_pending = true;
  m_pendingSsid = request.isVpn() ? request.connectionName : request.ssid;
  // NM is asking for one secret against a profile it already holds, so only the
  // password is missing; the rest of the 802.1X form would have nothing to fill.
  m_pendingEnterprise = false;
  m_pendingVpn = request.isVpn();
  m_pendingMessage = request.message;
  m_pendingVpnFields = request.fields;
  m_vpnFieldsDirty = true;
  m_focus = true;
  PanelManager::instance().requestLayout();
}

void NetworkCredentialPrompt::show(const AccessPointInfo& ap) {
  // The prompt asks for one thing at a time, so give up on what NM was asking for.
  if (m_pending && !m_pendingAccessPoint.has_value() && m_secrets != nullptr) {
    m_secrets->cancelSecret();
  }
  clear();
  m_pending = true;
  m_pendingSsid = ap.ssid;
  m_pendingAccessPoint = ap;
  m_pendingEnterprise = ap.isEnterprise();
  m_focus = true;
  if (m_pendingEnterprise) {
    // Say up front when this network cannot be joined with a password, rather
    // than after the user has filled in the whole form.
    setError(enterpriseBlockReason(ap));
  }
  PanelManager::instance().requestLayout();
}

void NetworkCredentialPrompt::submit(const std::string& password) {
  if (m_pendingAccessPoint.has_value() && m_pendingEnterprise) {
    // Every rejection below leaves the form open with a reason showing, so the
    // user can fix the field rather than watch the prompt close and nothing happen.
    if (const auto blocked = enterpriseBlockReason(*m_pendingAccessPoint); !blocked.empty()) {
      setError(blocked);
      PanelManager::instance().refresh();
      return;
    }
    const auto credentials = collectEnterpriseCredentials(password);
    const auto problem = network_enterprise::validate(credentials);
    if (problem != network_enterprise::Validation::Ok) {
      setError(validationMessage(problem));
      PanelManager::instance().refresh();
      return;
    }
    m_network->activateEnterpriseAccessPoint(*m_pendingAccessPoint, credentials);
  } else if (m_pendingAccessPoint.has_value()) {
    if (password.empty()) {
      return;
    }
    m_network->activateAccessPoint(*m_pendingAccessPoint, password);
  } else if (m_pendingVpn) {
    if (m_secrets != nullptr) {
      std::map<std::string, std::string> values;
      for (std::size_t i = 0; i < m_pendingVpnFields.size() && i < m_vpnInputs.size(); ++i) {
        values.emplace(m_pendingVpnFields[i].key, m_vpnInputs[i]->value());
      }
      m_secrets->submitSecrets(values);
    }
  } else if (m_secrets != nullptr) {
    m_secrets->submitSecret(password);
  }
  clear();
  PanelManager::instance().refresh();
}

void NetworkCredentialPrompt::cancel() {
  if (!m_pendingAccessPoint.has_value() && m_secrets != nullptr) {
    m_secrets->cancelSecret();
  }
  clear();
  PanelManager::instance().refresh();
}

void NetworkCredentialPrompt::clear() {
  m_pending = false;
  m_pendingEnterprise = false;
  m_pendingSsid.clear();
  m_pendingAccessPoint.reset();
  m_pendingVpn = false;
  m_pendingMessage.clear();
  m_pendingVpnFields.clear();
  if (m_form == nullptr) {
    return;
  }
  for (Input* input : m_vpnInputs) {
    input->setValue("");
  }
  m_vpnFieldsDirty = !m_vpnInputs.empty();
  m_passwordInput->setValue("");
  m_passwordInput->setPasswordRevealed(false);
  m_revealButton->setGlyph("eye");
  for (Input* input : {m_identityInput, m_anonymousIdentityInput, m_caCertInput, m_domainMatchInput}) {
    input->setValue("");
  }
  m_eapSelect->setSelectedIndexSilently(kDefaultOptionIndex);
  m_phase2Select->setSelectedIndexSilently(kPeapPhase2Index);
  m_phase2Select->setEnabled(false); // PEAP is the default, and it pins MSCHAPv2.
  setError({});
}

void NetworkCredentialPrompt::reset() {
  m_scroll = nullptr;
  m_form = nullptr;
  m_title = nullptr;
  m_error = nullptr;
  m_passwordInput = nullptr;
  m_revealButton = nullptr;
  m_enterpriseFields = nullptr;
  m_eapSelect = nullptr;
  m_phase2Select = nullptr;
  m_identityInput = nullptr;
  m_anonymousIdentityInput = nullptr;
  m_caCertInput = nullptr;
  m_domainMatchInput = nullptr;
  m_message = nullptr;
  m_vpnFields = nullptr;
  m_vpnInputs.clear();
  if (m_pendingAccessPoint.has_value()) {
    clear();
  }
}

void NetworkCredentialPrompt::requestFocus() {
  if (m_pending) {
    m_focus = true;
  }
}

void NetworkCredentialPrompt::setSurfaceOpacity(float opacity) {
  m_surfaceOpacity = opacity;
  if (m_form == nullptr) {
    return;
  }
  for (auto* input : {m_passwordInput, m_identityInput, m_anonymousIdentityInput, m_domainMatchInput, m_caCertInput}) {
    input->setSurfaceOpacity(opacity);
  }
  for (auto* select : {m_eapSelect, m_phase2Select}) {
    select->setSurfaceOpacity(opacity);
  }
  for (Input* input : m_vpnInputs) {
    input->setSurfaceOpacity(opacity);
  }
}

std::optional<std::string> NetworkCredentialPrompt::networkSsid() const {
  return m_pending && !m_pendingVpn ? std::optional(m_pendingSsid) : std::nullopt;
}

bool NetworkCredentialPrompt::belongsToRow(const std::string& ssid) const {
  return m_pending
      && !m_pendingVpn
      && !m_pendingSsid.empty()
      && ssid == m_pendingSsid
      && m_form->parent() == m_scroll->content();
}

std::unique_ptr<Node> NetworkCredentialPrompt::takeForRow() {
  m_title->setVisible(false);
  return m_scroll->content()->removeChild(m_form);
}

void NetworkCredentialPrompt::park() {
  auto* content = m_scroll->content();
  if (m_form->parent() != content) {
    content->insertChildAt(0, m_form->parent()->removeChild(m_form));
  }
  m_title->setVisible(true);
}
