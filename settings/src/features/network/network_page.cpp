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

    std::expected<wire::Status, std::string> snapshot() {
      auto state = desktop::ipc::networkStatus(desktop::ipc::socketPath(), std::chrono::steady_clock::now() + 150ms);
      if (state) {
        std::ranges::stable_sort(state->profiles, {}, &wire::Profile::name);
      }
      return state;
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

  NetworkPage::NetworkPage(NetworkHost host) : m_host(std::move(host)), m_state(snapshot, [this] { show(); }) {}

  void NetworkPage::show() {
    const auto& status = *m_state.latest();
    // Desktop owns the authorization timeout. Only give up locally if Desktop stops answering.
    if (m_pending && status && status->operation == m_pending->token && status->result == wire::pending) {
      m_pending->lastReply = Clock::now();
    } else if (m_pending && (status || Clock::now() - m_pending->lastReply >= 5s)) {
      const bool matched = status && status->operation == m_pending->token;
      m_pending.reset();
      if (matched && status->result == wire::saved) {
        if (m_draft) {
          m_host.dialogs.close();
        }
        m_host.feedback(i18n::tr("settings.network.saved"), Notice::Success);
      } else {
        if (m_draft) {
          showEditor();
        }
        if (!matched || status->result == wire::unconfirmed) {
          m_host.feedback(i18n::tr("settings.network.unconfirmed"), Notice::Warning);
        } else if (status->result == wire::denied) {
          m_host.feedback(i18n::tr("settings.network.denied"), Notice::Error);
        } else {
          m_host.feedback(
              i18n::tr(status->result == wire::stale ? "settings.network.stale" : "settings.network.save-error"),
              Notice::Error
          );
        }
      }
    }
    // The host skips this during an edit. The next refresh then finds the same difference.
    if (m_shown != status) {
      m_host.requestBody();
    }
  }

  void NetworkPage::addList(Flex& content) {
    m_state.refresh();
    m_shown = m_state.latest();
    if (!m_shown) {
      content.addChild(infoBox(i18n::tr("settings.network.loading")));
      return;
    }
    const auto& status = *m_shown;
    if (!status) {
      const auto& error = status.error();
      const auto* key = error == wire::unavailable ? "settings.network.unavailable"
          : error.starts_with("unknown command: ") || error == wire::invalidStatus
          ? "settings.network.unsupported-desktop"
          : "settings.network.unreachable";
      content.addChild(infoBox(i18n::tr(key)));
      return;
    }
    if (!status->managed || status->profiles.empty()) {
      content.addChild(infoBox(i18n::tr(status->managed ? "settings.network.empty" : "settings.network.unmanaged")));
      return;
    }
    for (const auto& profile : status->profiles) {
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
    if (wire::showsAddresses(original, ip)) {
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
      m_save->setEnabled(m_draft->original != wire::profileForSave(*m_draft) && !m_pending);
    }
  }

  void NetworkPage::submit() {
    if (!m_draft || m_pending) {
      return;
    }
    wire::Edit edit{m_draft->original, wire::profileForSave(*m_draft), {}};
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
    m_pending = Pending{edit.token};
    m_state.reread();
    showEditor();
  }
} // namespace pollen
