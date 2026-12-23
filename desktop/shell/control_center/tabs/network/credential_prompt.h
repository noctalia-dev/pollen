#pragma once

#include "dbus/network/enterprise_credentials.h"
#include "dbus/network/network_secret_agent.h"
#include "dbus/network/network_types.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

class Button;
class Flex;
class INetworkService;
class Input;
class Label;
class Node;
class ScrollView;
class Select;

// The form that asks for a Wi-Fi password, 802.1X credentials or the secrets a VPN plugin wants, for a
// network the user picked or on request of NetworkManager. The request outlives the form: closing the
// panel leaves it pending.
class NetworkCredentialPrompt {
public:
  NetworkCredentialPrompt(INetworkService* network, NetworkSecretAgent* secrets);
  ~NetworkCredentialPrompt();
  NetworkCredentialPrompt(const NetworkCredentialPrompt&) = delete;
  NetworkCredentialPrompt& operator=(const NetworkCredentialPrompt&) = delete;

  // The form's home is the content of `scroll`, where the caller adds the returned node.
  std::unique_ptr<Flex> create(ScrollView& scroll, float scale);
  // Forgets the freed nodes, and the network the user picked.
  void reset();

  void show(const AccessPointInfo& ap);
  void sync();
  // Moves keyboard focus into the prompt once after it appears.
  void focusPending();
  // Focuses a prompt that arrived while the tab was hidden.
  void requestFocus();
  void setSurfaceOpacity(float opacity);

  // SSID a Wi-Fi prompt is for, which may be empty.
  std::optional<std::string> networkSsid() const;
  // The form is at home and belongs in the row of `ssid`.
  bool belongsToRow(const std::string& ssid) const;
  bool focusRequested() const noexcept { return m_focus; }
  // Hands the form over to a list row.
  std::unique_ptr<Node> takeForRow();
  // Brings the form home, before the rows are rebuilt.
  void park();

private:
  void show(const NetworkSecretAgent::SecretRequest& request);
  void submit(const std::string& password);
  void cancel();
  void clear();
  // Recreates one input per field of the pending VPN request.
  void rebuildVpnFields();
  // Reads the enterprise form back out. Password comes from the shared field.
  network_enterprise::EnterpriseCredentials collectEnterpriseCredentials(const std::string& password) const;
  // Shows a message inside the prompt; empty hides the row. The prompt stays open so the user can
  // correct what is wrong.
  void setError(const std::string& message);
  // Reason this access point cannot be joined with a password, empty when it can.
  std::string enterpriseBlockReason(const AccessPointInfo& ap) const;

  INetworkService* m_network = nullptr;
  NetworkSecretAgent* m_secrets = nullptr;

  ScrollView* m_scroll = nullptr;
  float m_scale = 1.0F;
  float m_surfaceOpacity = 1.0F;

  Flex* m_form = nullptr;
  Label* m_title = nullptr;
  Label* m_error = nullptr;
  Input* m_passwordInput = nullptr;
  Button* m_revealButton = nullptr;
  // 802.1X form. Hidden for pre-shared-key networks, which keep the single
  // password field below it.
  Flex* m_enterpriseFields = nullptr;
  Select* m_eapSelect = nullptr;
  Select* m_phase2Select = nullptr;
  Input* m_identityInput = nullptr;
  Input* m_anonymousIdentityInput = nullptr;
  Input* m_caCertInput = nullptr;
  Input* m_domainMatchInput = nullptr;
  // VPN prompts: the plugin's explanation, and one input per field it asked for,
  // in place of the single password field.
  Label* m_message = nullptr;
  Flex* m_vpnFields = nullptr;
  std::vector<Input*> m_vpnInputs;

  bool m_pending = false;
  bool m_pendingEnterprise = false;
  bool m_focus = false;
  std::string m_pendingSsid;
  // Set when the user picked the network, unset when NetworkManager asked.
  std::optional<AccessPointInfo> m_pendingAccessPoint;
  bool m_pendingVpn = false;
  std::string m_pendingMessage;
  std::vector<NetworkSecretAgent::SecretField> m_pendingVpnFields;
  bool m_vpnFieldsDirty = false;
};
