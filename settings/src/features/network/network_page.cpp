#include "features/network/network_page.h"

#include "pollen-desktop-ipc/client.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <glib.h>

namespace pollen {
  using namespace parts;
  using namespace std::chrono_literals;
  namespace wire = desktop::ipc::network;
  namespace {
    std::string kindName(std::string_view kind) {
      if (kind == wire::wired) {
        return i18n::tr("settings.network.ethernet");
      }
      if (kind == wire::cellular) {
        return i18n::tr("settings.network.cellular");
      }
      return i18n::tr("settings.network.wifi");
    }

    std::string_view kindIcon(std::string_view kind) {
      if (kind == wire::wired) {
        return "ethernet";
      }
      return kind == wire::cellular ? "cell-signal-1" : "wifi";
    }

    bool showAddresses(const wire::Ip& original, const wire::Ip& draft) {
      return draft.method == wire::manual
          || (draft.method == wire::automatic
              && original.method == wire::automatic
              && (!original.addresses.empty() || !original.gateway.empty()));
    }

    // Keep typed values when switching methods, but never save fields hidden by the final choice.
    wire::Profile profileForSave(const wire::Edit& draft) {
      auto profile = draft.updated;
      for (bool ipv6 : {false, true}) {
        auto& ip = ipv6 ? profile.ipv6 : profile.ipv4;
        const auto& original = ipv6 ? draft.original.ipv6 : draft.original.ipv4;
        if (ip.method == wire::disabled) {
          ip = original.method == wire::disabled ? original : wire::Ip{.method = wire::disabled};
        } else if (ip.method == wire::automatic && !showAddresses(original, ip)) {
          ip.addresses.clear();
          ip.gateway.clear();
        }
      }
      return profile;
    }

    std::string validationMessage(wire::IpError error, bool ipv6) {
      const auto family = i18n::tr(ipv6 ? "settings.network.ipv6" : "settings.network.ipv4");
      switch (error) {
      case wire::IpError::Method:
        return i18n::tr("settings.network.unsupported", "family", family);
      case wire::IpError::Address:
        return i18n::tr("settings.network.invalid-address", "family", family);
      case wire::IpError::Gateway:
        return i18n::tr("settings.network.invalid-gateway", "family", family);
      case wire::IpError::Dns:
        return i18n::tr("settings.network.invalid-dns", "family", family);
      }
      return {};
    }
  } // namespace

  NetworkPage::NetworkPage(NetworkHost host) : m_host(std::move(host)) {}

  std::expected<NetworkPage::Status, std::string> NetworkPage::snapshot() {
    auto state = desktop::ipc::networkStatus(desktop::ipc::socketPath(), Clock::now() + 150ms);
    if (state) {
      std::ranges::stable_sort(state->profiles, {}, &wire::Profile::name);
    }
    return state;
  }

  void NetworkPage::refresh() {
    auto next = snapshot();
    bool changed = next != m_status;
    m_status = std::move(next);
    if (m_pending
        && ((m_status && (m_status->operation != m_pending->token || m_status->result != wire::pending))
            || Clock::now() >= m_pending->deadline)) {
      const bool matched = m_status && m_status->operation == m_pending->token;
      m_pending.reset();
      if (matched && m_status->result == wire::saved) {
        if (m_draft) {
          m_host.dialogs.close();
        }
        m_host.feedback(i18n::tr("settings.network.saved"), Notice::Success);
      } else {
        if (m_draft) {
          showEditor();
        }
        const bool stale = matched && m_status->result == wire::stale;
        m_host.feedback(i18n::tr(stale ? "settings.network.stale" : "settings.network.save-error"), Notice::Error);
      }
      changed = true;
    }
    if (changed) {
      m_host.requestBody();
    }
  }

  void NetworkPage::addList(Flex& content) {
    m_status = snapshot();
    if (!m_status) {
      const auto& error = m_status.error();
      const auto* key = error == wire::unavailable ? "settings.network.unavailable"
          : error.starts_with("unknown command: ") || error == wire::invalidStatus
          ? "settings.network.unsupported-desktop"
          : "settings.network.unreachable";
      content.addChild(infoBox(i18n::tr(key)));
      return;
    }
    if (!m_status->managed || m_status->profiles.empty()) {
      content.addChild(infoBox(i18n::tr(m_status->managed ? "settings.network.empty" : "settings.network.unmanaged")));
      return;
    }
    for (const auto& profile : m_status->profiles) {
      auto line = row(Style::spaceMd);
      line->setPadding(Style::spaceMd);
      line->setStyleRadius(Style::radiusMd);
      auto glyph = icon(kindIcon(profile.kind));
      auto title = text(profile.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      title->setEllipsize(TextEllipsize::End);
      auto mode = profile.autoconnect
          ? i18n::tr("settings.network.automatic-priority", "priority", std::to_string(profile.priority))
          : i18n::tr("settings.network.manual-connect");
      auto detail = text(kindName(profile.kind) + "  ·  " + mode, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
      auto arrow = icon("chevron-right", Style::fontSizeTitle);
      ActionOverlayOptions options{
          .style = {},
          .parts = {
              {glyph.get()},
              {title.get()},
              {detail.get(), ColorRole::OnSurfaceVariant},
              {arrow.get(), ColorRole::OnSurfaceVariant}
          }
      };
      auto copy = column(Style::spaceXs);
      copy->setFlexGrow(1);
      copy->addChild(std::move(title));
      copy->addChild(std::move(detail));
      line->addChild(std::move(glyph));
      line->addChild(std::move(copy));
      line->addChild(std::move(arrow));
      auto item = ui::actionItem(
          std::move(line),
          [this, profile] {
            if (m_pending) {
              m_host.feedback(i18n::tr("settings.network.saving"), Notice::Info);
              return;
            }
            m_draft = wire::Edit{profile, profile, {}};
            showEditor();
          },
          std::move(options)
      );
      item->setTabFocusKey("network.profile." + profile.uuid);
      content.addChild(std::move(item));
    }
  }

  void NetworkPage::showEditor() {
    m_host.dialogs.open([this] {
      return Dialog{
          .glyph = std::string(kindIcon(m_draft->original.kind)),
          .title = m_draft->original.name,
          .width = kFormWidth,
          .height = kFormHeight,
          .content =
              DraftContent{
                  .fill =
                      [this](ScrollView& body, Flex& footer) {
                        buildEditor(*body.content());
                        buildFooter(footer);
                      },
              },
          .onClose = [this] {
            m_save = nullptr;
            m_draft.reset();
          },
      };
    });
  }

  void NetworkPage::addIp(Flex& content, bool ipv6) {
    auto& ip = ipv6 ? m_draft->updated.ipv6 : m_draft->updated.ipv4;
    auto family = i18n::tr(ipv6 ? "settings.network.ipv6" : "settings.network.ipv4");
    if (!wire::editable(ip)) {
      content.addChild(infoBox(i18n::tr("settings.network.unsupported", "family", family)));
      return;
    }
    auto& group = optionGroup(content, family);
    auto method = row();
    method->setPadding(Style::spaceMd);
    const std::size_t selected = ip.method == wire::automatic ? 0 : ip.method == wire::manual ? 1 : 2;
    method->addChild(
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = i18n::tr("settings.network.automatic")},
                    {.label = i18n::tr("settings.network.manual")},
                    {.label = i18n::tr("settings.network.disabled")}
                },
            .selectedIndex = selected,
            .fontSize = Style::fontSizeBody,
            .compact = true,
            .equalSegmentWidths = true,
            .height = Style::controlHeight,
            .flexGrow = 1,
            .onChange = [this, &ip](std::size_t index) {
              ip.method = index == 0 ? wire::automatic : index == 1 ? wire::manual : wire::disabled;
              showEditor();
            },
        })
    );
    group.addChild(std::move(method));
    if (ip.method == wire::disabled) {
      return;
    }
    auto input = [&group, this,
                  ipv6](std::string& field, const char* key, std::string_view hint, std::string placeholder) {
      auto line = fieldRow(i18n::tr(key), hint);
      auto edit = ui::input(
          {.value = field,
           .placeholder = std::move(placeholder),
           .width = 290,
           .height = Style::controlHeight,
           .onChange = [this, &field](const std::string& value) {
             field = value;
             updateSave();
           }}
      );
      edit->inputArea()->setTabFocusKey(std::string(ipv6 ? "ipv6." : "ipv4.") + key);
      line->addChild(std::move(edit));
      group.addChild(std::move(line));
    };
    const auto& original = ipv6 ? m_draft->original.ipv6 : m_draft->original.ipv4;
    if (showAddresses(original, ip)) {
      input(
          ip.addresses, "settings.network.addresses", i18n::tr("settings.network.address-hint"),
          ipv6 ? "2001:db8::10/64" : "192.0.2.10/24"
      );
      input(ip.gateway, "settings.network.gateway", {}, i18n::tr("settings.network.optional"));
    }
    if (ip.method == wire::automatic) {
      auto dns = fieldRow(i18n::tr("settings.network.auto-dns"));
      dns->addChild(ui::toggle({.checkedImmediate = !ip.ignoreAutoDns, .onChange = [this, &ip](bool enabled) {
                                  ip.ignoreAutoDns = !enabled;
                                  updateSave();
                                }}));
      group.addChild(std::move(dns));
    }
    input(ip.dns, "settings.network.dns", i18n::tr("settings.network.dns-hint"), i18n::tr("settings.network.optional"));
  }

  void NetworkPage::buildEditor(Flex& content) {
    m_save = nullptr;
    if (m_pending) {
      content.addChild(infoBox(i18n::tr("settings.network.saving")));
      return;
    }
    auto& profile = m_draft->updated;
    auto& group = optionGroup(content, {});
    auto automatic = fieldRow(i18n::tr("settings.network.autoconnect"));
    automatic->addChild(
        ui::toggle({.checkedImmediate = profile.autoconnect, .onChange = [this, &profile](bool enabled) {
                      profile.autoconnect = enabled;
                      updateSave();
                    }})
    );
    group.addChild(std::move(automatic));
    auto priority = fieldRow(i18n::tr("settings.network.priority"), i18n::tr("settings.network.priority-hint"));
    priority->addChild(
        ui::stepper({
            .minValue = wire::minPriority,
            .maxValue = wire::maxPriority,
            .value = profile.priority,
            .onValueChanged = [this, &profile](int value) {
              profile.priority = value;
              updateSave();
            },
        })
    );
    group.addChild(std::move(priority));
    addIp(content, false);
    addIp(content, true);
  }

  void NetworkPage::buildFooter(Flex& footer) {
    const auto close = [this] { m_host.dialogs.close(); };
    footer.addChild(ui::spacer());
    if (m_pending) {
      footer.addChild(button(i18n::tr("common.close"), "", close, ButtonVariant::Outline));
      return;
    }
    footer.addChild(button(i18n::tr("common.cancel"), "", close, ButtonVariant::Outline));
    auto save = button(i18n::tr("settings.network.save"), "check", [this] { submit(); }, ButtonVariant::Primary);
    m_save = save.get();
    footer.addChild(std::move(save));
    updateSave();
  }

  void NetworkPage::updateSave() {
    if (m_save && m_draft) {
      m_save->setEnabled(m_draft->original != profileForSave(*m_draft) && !m_pending);
    }
  }

  void NetworkPage::submit() {
    if (!m_draft || m_pending) {
      return;
    }
    wire::Edit edit{m_draft->original, profileForSave(*m_draft), {}};
    for (bool ipv6 : {false, true}) {
      const auto& ip = ipv6 ? edit.updated.ipv6 : edit.updated.ipv4;
      const auto& original = ipv6 ? edit.original.ipv6 : edit.original.ipv4;
      auto result = wire::parseChanges(original, ip, ipv6);
      if (!result) {
        m_host.feedback(validationMessage(result.error(), ipv6), Notice::Error);
        return;
      }
    }
    auto* token = g_uuid_string_random();
    edit.token = token;
    g_free(token);
    auto reply = desktop::ipc::networkSave(desktop::ipc::socketPath(), edit, Clock::now() + 2s);
    if (!reply) {
      m_host.feedback(
          i18n::tr(reply.error() == wire::stale ? "settings.network.stale" : "settings.network.save-error"),
          Notice::Error
      );
      return;
    }
    m_pending = Pending{edit.token, Clock::now() + 90s};
    showEditor();
  }
} // namespace pollen
