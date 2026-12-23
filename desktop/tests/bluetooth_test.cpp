#include "config/types/bluetooth.h"
#include "dbus/bluetooth/bluetooth_ipc.h"
#include "dbus/bluetooth/bluetooth_service.h"
#include "dbus/system_bus.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/bluetooth_json.h"
#include "pollen-desktop-ipc/commands.h"
#include "test_check.h"

#include <chrono>
#include <gio/gio.h>
#include <thread>

namespace {
  namespace wire = pollen::desktop::ipc::bluetooth;
  namespace cmd = pollen::desktop::ipc::cmd;
  using wire::Action;
  constexpr auto adapterInterface = "org.bluez.Adapter1";
  constexpr auto deviceInterface = "org.bluez.Device1";
  constexpr auto remote = "AA:BB:CC:DD:EE:FF";

  // The same peripheral can be paired to both adapters with different local names.
  struct Radio {
    sdbus::ObjectPath path;
    std::string address, name, alias;
    bool powered = true, visible = false, trusted = false, connected = true;
    int scans = 0;
    std::unique_ptr<sdbus::IObject> adapter, device;

    void install(sdbus::IConnection& bus) {
      adapter = sdbus::createObject(bus, path);
      adapter
          ->addVTable(
              sdbus::registerProperty("Address").withGetter([this] { return address; }),
              sdbus::registerProperty("Powered").withGetter([this] { return powered; }).withSetter([this](bool value) {
                powered = value;
                adapter->emitPropertiesChangedSignal(adapterInterface);
              }),
              sdbus::registerProperty("Discoverable")
                  .withGetter([this] { return visible; })
                  .withSetter([this](bool value) {
                    visible = value;
                    adapter->emitPropertiesChangedSignal(adapterInterface);
                  }),
              sdbus::registerProperty("Alias").withGetter(
                                                  [this] { return name; }
              ).withSetter([this](const std::string& value) {
                name = value;
                adapter->emitPropertiesChangedSignal(adapterInterface);
              }),
              sdbus::registerMethod("StartDiscovery").implementedAs([this] { ++scans; }),
              sdbus::registerMethod("StopDiscovery").implementedAs([this] { --scans; }),
              sdbus::registerMethod("RemoveDevice").implementedAs([this](const sdbus::ObjectPath& target) {
                TEST_CHECK(device && device->getObjectPath() == target);
                device->emitInterfacesRemovedSignal();
                device.reset();
              })
          )
          .forInterface(adapterInterface);
      device = sdbus::createObject(bus, sdbus::ObjectPath{path + "/dev_AA_BB_CC_DD_EE_FF"});
      device
          ->addVTable(
              sdbus::registerProperty("Address").withGetter([] { return std::string(remote); }),
              sdbus::registerProperty("Adapter").withGetter([this] { return path; }),
              sdbus::registerProperty("Alias").withGetter(
                                                  [this] { return alias; }
              ).withSetter([this](const std::string& value) {
                alias = value;
                device->emitPropertiesChangedSignal(deviceInterface);
              }),
              sdbus::registerProperty("Paired").withGetter([] { return true; }),
              sdbus::registerProperty("Trusted").withGetter([this] { return trusted; }).withSetter([this](bool value) {
                trusted = value;
                device->emitPropertiesChangedSignal(deviceInterface);
              }),
              sdbus::registerProperty("Connected").withGetter([this] { return connected; }),
              sdbus::registerMethod("Connect").implementedAs([this] {
                connected = true;
                device->emitPropertiesChangedSignal(deviceInterface);
              }),
              sdbus::registerMethod("Disconnect").implementedAs([this] {
                connected = false;
                device->emitPropertiesChangedSignal(deviceInterface);
              })
          )
          .forInterface(deviceInterface);
      device->addVTable(
                sdbus::registerProperty("Percentage").withGetter([] { return std::uint8_t{73}; })
      ).forInterface("org.bluez.Battery1");
    }
  };

  void testBluetooth(const char* address) {
    TEST_CHECK(address && *address && g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, true));
    auto server = sdbus::createSessionBusConnectionWithAddress(address);
    server->requestName(sdbus::ServiceName{"org.bluez"});
    auto root = sdbus::createObject(*server, sdbus::ObjectPath{"/"});
    root->addObjectManager();
    Radio first{sdbus::ObjectPath{"/org/bluez/hci0"}, "10:11:12:13:14:15", "Built-in", "Headphones"};
    Radio usb{sdbus::ObjectPath{"/org/bluez/hci1"}, "20:21:22:23:24:25", "USB", "Studio"};
    first.install(*server);
    usb.install(*server);

    SystemBus bus;
    BluetoothService service(bus, nullptr);
    IpcService ipc;
    bluetooth::registerIpc(service, ipc, {});
    auto wait = [&](auto done) {
      using namespace std::chrono_literals;
      const auto deadline = std::chrono::steady_clock::now() + 3s;
      while (!done()) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        server->processPendingEvent();
        bus.processPendingEvents();
        std::this_thread::sleep_for(1ms);
      }
    };
    auto status = [&] {
      auto reply = ipc.dispatch({{"cmd", cmd::bluetoothStatus}});
      TEST_CHECK(reply);
      return reply->get<wire::Status>();
    };
    auto send = [&](const wire::Request& action) {
      nlohmann::json request = action;
      request["cmd"] = cmd::bluetoothAction;
      auto reply = ipc.dispatch(request);
      return reply && *reply == true;
    };
    wait([&] { return service.hasStateSnapshot(); });
    TEST_CHECK(status().adapters.size() == 2 && status().active == first.address);
    TEST_CHECK(status().devices.size() == 1 && status().devices.front().address == remote);
    TEST_CHECK(service.devices().front().hasBattery && service.devices().front().batteryPercent == 73);
    TEST_CHECK(!send({Action::RenameDevice, first.address, remote, "bad\nname"}));
    TEST_CHECK(!send({Action::Trust, first.address, "unknown"}));
    TEST_CHECK(!ipc.dispatch({{"cmd", cmd::bluetoothAction}, {"adapter", 123}}));
    auto reject = [&](const char* action, const char* device = "") {
      TEST_CHECK(!ipc.dispatch(
          {{"cmd", cmd::bluetoothAction},
           {"action", action},
           {"adapter", service.state().address},
           {"device", device},
           {"name", ""}}
      ));
    };
    reject("enable");
    reject("disable");
    reject("scan");
    service.startDiscovery();
    service.startDiscovery();
    wait([&] { return first.scans == 1; });

    BluetoothConfig config{.preferredAdapter = usb.address};
    service.applyConfig(config);
    wait([&] { return first.scans == 0; });
    TEST_CHECK(first.powered && service.firstConnectedAlias() == "Studio" && service.devices().size() == 1);
    TEST_CHECK(status().active == usb.address && !send({Action::Forget, first.address, remote}));
    TEST_CHECK(send({Action::RenameAdapter, usb.address, {}, "Laptop"}));
    TEST_CHECK(send({Action::RenameDevice, usb.address, remote, "Desk"}));
    TEST_CHECK(send({Action::Trust, usb.address, remote}));
    TEST_CHECK(send({Action::Show, usb.address}));
    wait([&] {
      return service.state().adapterName == "Laptop"
          && service.firstConnectedAlias() == "Desk"
          && status().devices.front().trusted
          && status().discoverable;
    });
    TEST_CHECK(first.name == "Built-in" && first.alias == "Headphones" && !first.trusted && !first.visible);
    const auto paired = status();
    const auto path = service.devices().front().path;
    reject("disconnect", remote);
    TEST_CHECK(service.disconnectDevice(path));
    wait([&] { return !service.devices().front().connected; });
    TEST_CHECK(!service.devices().front().hasBattery && status() == paired);
    reject("connect", remote);
    TEST_CHECK(service.connect(path));
    wait([&] { return service.devices().front().connected; });
    TEST_CHECK(status() == paired);

    usb.adapter->emitInterfacesRemovedSignal();
    usb.device.reset();
    usb.adapter.reset();
    wait([&] { return status().active == first.address; });
    TEST_CHECK(status().devices.size() == 1 && service.firstConnectedAlias() == first.alias);
    TEST_CHECK(!send({Action::Forget, usb.address, remote}));
    usb.path = sdbus::ObjectPath{"/org/bluez/hci2"};
    usb.install(*server);
    usb.adapter->emitInterfacesAddedSignal();
    usb.device->emitInterfacesAddedSignal();
    wait([&] { return status().active == usb.address && service.firstConnectedAlias() == "Desk"; });
    TEST_CHECK(send({Action::Forget, usb.address, remote}));
    wait([&] { return status().devices.empty(); });
    TEST_CHECK(first.device && !usb.device);
    service.setPowered(false);
    wait([&] { return !status().powered; });
    TEST_CHECK(first.powered && !send({Action::Show, usb.address}));
    service.applyConfig({});
    TEST_CHECK(status().active == first.address && status().devices.size() == 1);
  }
} // namespace

int main() {
  auto* broker = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(broker);
  testBluetooth(g_test_dbus_get_bus_address(broker));
  g_test_dbus_down(broker);
  g_object_unref(broker);
}
