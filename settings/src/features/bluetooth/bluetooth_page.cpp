#include "features/bluetooth/bluetooth_page.h"

#include "app/toast.h"
#include "dialogs/dialogs.h"
#include "pollen-desktop-ipc/client.h"
#include "ui/controls/select.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <memory>

namespace pollen {
  using namespace parts;
  using namespace std::chrono_literals;
  namespace {
    namespace wire = desktop::ipc::bluetooth;
    using wire::Action;
    using Clock = std::chrono::steady_clock;

    std::optional<wire::Status> snapshot() {
      auto state = desktop::ipc::bluetoothStatus(desktop::ipc::socketPath(), Clock::now() + 150ms);
      if (!state) {
        return std::nullopt;
      }
      std::ranges::sort(state->devices, {}, &wire::Device::name);
      return std::move(*state);
    }

    bool applied(const wire::Status& state, const wire::Request& request) {
      auto dev = std::ranges::find(state.devices, request.device, &wire::Device::address);
      const bool found = dev != state.devices.end();
      switch (request.action) {
      case Action::Show:
      case Action::Hide:
        return state.discoverable == (request.action == Action::Show);
      case Action::RenameAdapter:
        return std::ranges::contains(state.adapters, wire::Adapter{request.adapter, request.name});
      case Action::RenameDevice:
        return found && dev->name == request.name;
      case Action::Trust:
      case Action::Untrust:
        return found && dev->trusted == (request.action == Action::Trust);
      case Action::Forget:
        return !found;
      case Action::Invalid:
        return false;
      }
      return false;
    }
  } // namespace

  BluetoothPage::BluetoothPage(PageHost page, SettingControls& controls)
      : m_page(std::move(page)), m_controls(controls), m_state(snapshot, [this] { show(); }) {}

  void BluetoothPage::show() {
    // The lazy paired list must use the adapter snapshot its heading was built for, so m_status waits for the rebuild.
    const auto& next = *m_state.latest();
    // The next refresh tries again when this one arrives during an edit.
    bool changed = (m_loading || next != m_status) && m_page.canRefresh();
    if (m_pending) {
      const bool current = next && next->active == m_pending->adapter;
      const bool done = current && applied(*next, *m_pending);
      if (!current || done || Clock::now() >= m_deadline) {
        if (!done) {
          m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
        }
        m_pending.reset();
        m_check.stop();
        changed = true;
      }
    }
    if (changed
        && m_page.navigation.location().domain == page(wire::page).domain
        && m_page.navigation.query().empty()) {
      m_page.requestBody(true);
    }
  }

  void BluetoothPage::send(Request request) {
    auto reply = desktop::ipc::bluetoothAction(desktop::ipc::socketPath(), request, Clock::now() + 2s);
    if (!reply || !reply->get<bool>()) {
      m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
    } else {
      // BlueZ confirms writes through property and interface changes after the IPC reply.
      m_deadline = Clock::now() + 6s;
      m_pending = std::move(request);
      m_check.startRepeating(250ms, [this] { refresh(); });
    }
    m_state.reread();
    m_page.requestBody(true);
  }

  bool BluetoothPage::addPreferences(Flex& summary) {
    m_state.refresh();
    m_loading = !m_state.latest();
    m_status = m_state.latest().value_or(std::nullopt);
    if (!m_status || m_status->active.empty()) {
      summary.addChild(infoBox(
          i18n::tr(
              m_loading      ? "settings.bluetooth.loading"
                  : m_status ? "settings.bluetooth.no-adapter"
                             : "settings.bluetooth.unavailable"
          )
      ));
      return false;
    }
    addAdapter(summary, *m_status);
    if (m_status->devices.empty()) {
      summary.addChild(infoBox(i18n::tr("settings.bluetooth.empty")));
      return false;
    }
    return true;
  }

  void BluetoothPage::addPaired(Flex& body, std::string_view title) {
    auto& devices = subgroup(body, title);
    for (const auto& device : m_status->devices) {
      addDevice(devices, device);
    }
  }

  void BluetoothPage::addAdapter(Flex& group, const Status& status) {
    const auto active = std::ranges::find(status.adapters, status.active, &wire::Adapter::address);
    if (active == status.adapters.end()) {
      return;
    }
    const auto address = status.active;

    const auto& field = setting(wire::adapterSetting);
    const auto preferred = selected(m_page.model, field.id);
    const bool fallback = !preferred.empty() && !StringUtils::equalsInsensitive(preferred, address);
    if (status.adapters.size() > 1 || fallback) {
      auto line = fieldRow(field.title(), fallback ? i18n::tr("settings.bluetooth.fallback") : "");
      StringList names, addresses;
      for (const auto& adapter : status.adapters) {
        names.push_back(adapter.name + "  ·  " + adapter.address);
        addresses.push_back(adapter.address);
      }
      line->addChild(
          ui::select(
              {.options = std::move(names),
               .selectedIndex = static_cast<std::size_t>(active - status.adapters.begin()),
               .notifyOnReselect = true,
               .enabled = !m_pending && m_controls.controlEnabled(field),
               .width = std::min(355.F, m_page.layout.width * 0.53F),
               .height = Style::controlHeight,
               .onSelectionChanged = [this, addresses = std::move(addresses),
                                      &field](std::size_t index, std::string_view) {
                 m_expanded.clear();
                 m_controls.change(field, addresses.at(index));
               }}
          )
      );
      m_controls.markHighlight(*line, field);
      group.addChild(std::move(line));
    }
    auto name = fieldRow(i18n::tr("settings.bluetooth.computer"), active->name);
    auto rename = button(
        i18n::tr("settings.bluetooth.rename"), "pencil",
        [this, address, label = active->name] { edit({Action::RenameAdapter, address}, label); }, ButtonVariant::Outline
    );
    rename->setEnabled(!m_pending);
    name->addChild(std::move(rename));
    group.addChild(std::move(name));
    auto visible = fieldRow(i18n::tr("settings.bluetooth.visible"), i18n::tr("settings.bluetooth.hint"));
    visible->addChild(
        ui::toggle(
            {.checkedImmediate = status.powered && status.discoverable,
             .enabled = status.powered && !m_pending,
             .onChange = [this, address](bool enabled) { send({enabled ? Action::Show : Action::Hide, address}); },
             .configure = [](Toggle& control) { control.setTabFocusKey("bluetooth.discoverable"); }}
        )
    );
    group.addChild(std::move(visible));
  }

  void BluetoothPage::addDevice(Flex& group, const Device& device) {
    const auto& status = *m_status;
    const auto address = device.address;
    const auto adapter = status.active;
    const auto key = adapter + "." + address;
    auto line = row(Style::spaceMd);
    padRow(*line);
    line->addChild(icon(device.glyph));
    line->addChild(copyBlock(device.name, {}, Style::fontSizeBody));
    const bool expanded = m_expanded == key;
    auto more = button("", expanded ? "chevron-up" : "chevron-down", [this, key, expanded] {
      m_expanded = expanded ? "" : key;
      m_page.requestBody(true);
    });
    more->setTooltip(i18n::tr("settings.bluetooth.details", "name", device.name));
    more->inputArea()->setTabFocusKey("bluetooth.details." + key);
    line->addChild(std::move(more));
    group.addChild(std::move(line));
    if (!expanded) {
      return;
    }
    auto trust = fieldRow(i18n::tr("settings.bluetooth.trusted"), i18n::tr("settings.bluetooth.trust-hint"));
    trust->addChild(
        ui::toggle(
            {.checkedImmediate = device.trusted,
             .enabled = !m_pending,
             .onChange = [this, adapter, address](bool enabled) {
               send({enabled ? Action::Trust : Action::Untrust, adapter, address});
             }}
        )
    );
    group.addChild(std::move(trust));
    auto details = fieldRow(i18n::tr("settings.bluetooth.address"), address);
    auto rename = button(
        i18n::tr("settings.bluetooth.rename"), "pencil",
        [this, adapter, address, label = device.name] { edit({Action::RenameDevice, adapter, address}, label); },
        ButtonVariant::Outline
    );
    rename->setEnabled(!m_pending);
    details->addChild(std::move(rename));
    auto forget = button(i18n::tr("settings.bluetooth.forget"), "trash", [this, adapter, address, label = device.name] {
      edit({Action::Forget, adapter, address}, label);
    });
    forget->setEnabled(!m_pending);
    details->addChild(std::move(forget));
    group.addChild(std::move(details));
  }

  void BluetoothPage::edit(Request request, const std::string& label) {
    const bool forget = request.action == Action::Forget;
    if (!forget) {
      request.name = label;
    }
    auto draft = std::make_shared<Request>(std::move(request));
    auto submit = [this, draft, forget] {
      if (!forget) {
        draft->name = StringUtils::trim(draft->name);
        if (!wire::validName(draft->name)) {
          m_page.toast.show(i18n::tr("settings.bluetooth.invalid-name"), Notice::Error);
          return;
        }
      }
      m_page.dialogs.close();
      send(*draft);
    };
    m_page.dialogs.open(
        [this, draft, label, forget, submit] {
          return Dialog{
              .glyph = "bluetooth",
              .title = i18n::tr(forget ? "settings.bluetooth.forget" : "settings.bluetooth.rename"),
              .width = 560,
              .content =
                  DraftContent{
                      .fill =
                          [this, draft, label, forget, submit](ScrollView& body, Flex& footer) {
                            if (forget) {
                              body.content()->addChild(infoBox(i18n::tr("settings.bluetooth.confirm", "name", label)));
                            } else {
                              auto& group = optionGroup(*body.content(), {});
                              textField(
                                  group, "settings.bluetooth.name", draft->name, 278,
                                  i18n::tr(
                                      draft->device.empty() ? "settings.bluetooth.computer-hint"
                                                            : "settings.bluetooth.name-hint"
                                  )
                              );
                            }
                            footer.addChild(ui::spacer());
                            footer.addChild(button(
                                i18n::tr("common.cancel"), "", [this] { m_page.dialogs.close(); },
                                ButtonVariant::Outline
                            ));
                            footer.addChild(button(
                                i18n::tr(forget ? "settings.bluetooth.forget" : "common.apply"),
                                forget ? "trash" : "check", submit,
                                forget ? ButtonVariant::Destructive : ButtonVariant::Primary
                            ));
                          }
                  },
              .submit = submit
          };
        },
        forget ? "" : "settings.bluetooth.name"
    );
  }
} // namespace pollen
