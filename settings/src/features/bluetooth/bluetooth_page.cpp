#include "features/bluetooth/bluetooth_page.h"

#include "app/toast.h"
#include "dialogs/dialogs.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/controls/select.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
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
      case Action::Enable:
      case Action::Disable:
        return state.powered == (request.action == Action::Enable);
      case Action::Show:
      case Action::Hide:
        return state.discoverable == (request.action == Action::Show);
      case Action::RenameAdapter:
        return std::ranges::contains(state.adapters, wire::Adapter{request.adapter, request.name});
      case Action::RenameDevice:
        return found && dev->name == request.name;
      case Action::Connect:
      case Action::Disconnect:
        return found && dev->connected == (request.action == Action::Connect);
      case Action::Trust:
      case Action::Untrust:
        return found && dev->trusted == (request.action == Action::Trust);
      case Action::Forget:
        return !found;
      case Action::Scan:
      case Action::Invalid:
        return false;
      }
      return false;
    }
  } // namespace

  BluetoothPage::BluetoothPage(PageHost page, SettingControls& controls)
      : m_page(std::move(page)), m_controls(controls) {}

  void BluetoothPage::refresh() {
    auto next = snapshot();
    bool changed = next != m_status;
    m_status = std::move(next);
    if (m_pending) {
      const bool current = m_status && m_status->active == m_pending->adapter;
      const bool done = current && applied(*m_status, *m_pending);
      const bool connectFailed = current
          && m_pending->action == Action::Connect
          && !done
          && std::ranges::none_of(m_status->devices, [this](const auto& dev) {
                                   return dev.address == m_pending->device && dev.connecting;
                                 });
      if (!current || done || connectFailed || Clock::now() >= m_deadline) {
        if (!done) {
          m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
        }
        m_pending.reset();
        m_check.stop();
        changed = true;
      }
    }
    if (changed && m_page.navigation.location().page == wire::page && m_page.navigation.query().empty()) {
      m_page.requestBody(true);
    }
  }

  void BluetoothPage::send(Request request) {
    auto reply = desktop::ipc::bluetoothAction(desktop::ipc::socketPath(), request, Clock::now() + 2s);
    if (!reply || !reply->get<bool>()) {
      m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
    } else if (request.action != Action::Scan) {
      // BlueZ confirms writes through property and interface changes after the IPC reply.
      m_deadline = Clock::now() + (request.action == Action::Connect ? 30s : 6s);
      m_pending = std::move(request);
      m_check.startRepeating(250ms, [this] { refresh(); });
    }
    m_page.requestBody(true);
  }

  void BluetoothPage::addList(Flex& content) {
    m_status = snapshot();
    if (!m_status || m_status->active.empty()) {
      content.addChild(
          infoBox(i18n::tr(m_status ? "settings.bluetooth.no-adapter" : "settings.bluetooth.unavailable"))
      );
      return;
    }
    const auto& status = *m_status;
    addAdapter(optionGroup(content, {}), status);
    auto header = row();
    auto title = sectionTitle(i18n::tr("settings.bluetooth.paired"));
    title->setFlexGrow(1);
    header->addChild(std::move(title));
    auto add = addButton(i18n::tr("settings.bluetooth.add"), [this, adapter = status.active] {
      constexpr std::array<std::string_view, 2> args{desktop::ipc::control_center::panel, wire::page};
      if (!desktop::ipc::command(
              desktop::ipc::socketPath(), desktop::ipc::cmd::panelOpen, args, {}, Clock::now() + 2s
          )) {
        m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
        return;
      }
      send({Action::Scan, adapter});
    });
    add->setEnabled(status.powered && !m_pending);
    add->inputArea()->setTabFocusKey("bluetooth.add");
    header->addChild(std::move(add));
    content.addChild(std::move(header));
    if (status.devices.empty()) {
      content.addChild(infoBox(i18n::tr(status.powered ? "settings.bluetooth.empty" : "settings.bluetooth.off")));
      return;
    }
    auto& devices = optionGroup(content, {});
    for (const auto& device : status.devices) {
      addDevice(devices, device);
    }
  }

  void BluetoothPage::addAdapter(Flex& group, const Status& status) {
    const auto active = std::ranges::find(status.adapters, status.active, &wire::Adapter::address);
    if (active == status.adapters.end()) {
      return;
    }
    const auto address = status.active;
    const auto* summary = status.powered ? "settings.bluetooth.on"
        : status.blocked                 ? "settings.bluetooth.blocked"
                                         : "settings.bluetooth.off";
    auto power = fieldRow(i18n::tr("settings.bluetooth.power"), i18n::tr(summary));
    power->addChild(
        ui::toggle(
            {.checkedImmediate = status.powered,
             .enabled = !m_pending,
             .onChange = [this, address](bool enabled) { send({enabled ? Action::Enable : Action::Disable, address}); },
             .configure = [](Toggle& control) { control.setTabFocusKey("bluetooth.power"); }}
        )
    );
    group.addChild(std::move(power));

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
    line->setPadding(Style::spaceMd);
    line->addChild(icon(device.glyph));
    auto detail = i18n::tr(
        device.connecting      ? "settings.bluetooth.connecting"
            : device.connected ? "settings.bluetooth.connected"
                               : "settings.bluetooth.disconnected"
    );
    if (device.battery >= 0) {
      detail += "  ·  " + i18n::tr("settings.bluetooth.battery", "level", std::to_string(device.battery));
    }
    line->addChild(copyBlock(device.name, detail, Style::fontSizeBody));
    const auto action = device.connected ? Action::Disconnect : Action::Connect;
    auto connect = button(
        i18n::tr(device.connected ? "settings.bluetooth.disconnect" : "settings.bluetooth.connect"), "",
        [this, action, adapter, address] { send({action, adapter, address}); }, ButtonVariant::Outline
    );
    connect->setEnabled(status.powered && !device.connecting && !m_pending);
    connect->inputArea()->setTabFocusKey("bluetooth.connect." + key);
    line->addChild(std::move(connect));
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
