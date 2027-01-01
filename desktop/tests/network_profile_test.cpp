#include "dbus/network/enterprise_credentials.h"
#include "dbus/network/nm_portal.h"
#include "dbus/network/nm_profile.h"
#include "dbus/network/nm_saved_connections.h"
#include "dbus/system_bus.h"
#include "pollen-desktop-ipc/network_json.h"
#include "test_check.h"

#include <arpa/inet.h>
#include <chrono>
#include <cstring>
#include <gio/gio.h>
#include <thread>

namespace {
  using namespace nm_dbus;
  namespace wire = pollen::desktop::ipc::network;

  ConnectionSettings example() {
    ConnectionSettings settings;
    auto& connection = settings["connection"];
    connection["uuid"] = sdbus::Variant{std::string("abc")};
    connection["type"] = sdbus::Variant{std::string("802-11-wireless")};
    connection["id"] = sdbus::Variant{std::string("Library")};
    settings["802-11-wireless"]["mode"] = sdbus::Variant{std::string("infrastructure")};
    settings["802-11-wireless-security"]["key-mgmt"] = sdbus::Variant{std::string("wpa-psk")};
    settings["ipv4"]["method"] = sdbus::Variant{std::string("auto")};
    settings["ipv4"]["route-metric"] = sdbus::Variant{std::int64_t{15}};
    settings["ipv4"]["dns"] = sdbus::Variant{std::vector<std::uint32_t>{htonl(0xc0000201)}};
    settings["ipv6"]["method"] = sdbus::Variant{std::string("auto")};
    return settings;
  }

  void saveOnPrivateBus(const char* address) {
    // Both endpoints use the throwaway broker, even when the host runs NetworkManager.
    TEST_CHECK(address && *address && g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, true));
    auto server = sdbus::createSessionBusConnectionWithAddress(address);
    server->requestName(kNmBusName);
    SystemBus client;
    TEST_CHECK(client.isNameOwner(kNmBusName, server->getUniqueName()));
    const sdbus::ObjectPath path{"/org/freedesktop/NetworkManager/Settings/77"};
    auto root = sdbus::createObject(*server, kNmSettingsObjectPath);
    root->addVTable(
            sdbus::registerMethod("ListConnections").implementedAs([&] { return std::vector{path}; })
    ).forInterface(kNmSettingsInterface);
    auto settings = example();
    unsigned writes = 0;
    std::string updateError;
    auto connection = sdbus::createObject(*server, path);
    connection
        ->addVTable(
            sdbus::registerProperty("Flags").withGetter([] { return 0U; }),
            sdbus::registerProperty("VersionId").withGetter([] { return std::uint64_t{9}; }),
            sdbus::registerMethod("GetSettings").implementedAs([&] { return settings; }),
            sdbus::registerMethod("Update2").implementedAs([&](ConnectionSettings next, std::uint32_t flags,
                                                               const VariantMap& args) {
              TEST_CHECK(flags == k_nmSettingsUpdate2FlagToDisk && args.at("version-id").get<std::uint64_t>() == 9);
              if (!updateError.empty()) {
                throw sdbus::Error{sdbus::Error::Name{updateError}, "save refused"};
              }
              ++writes;
              settings = std::move(next);
              return VariantMap{};
            })
        )
        .forInterface(kNmSettingsConnectionInterface);
    const auto waitFor = [&](auto done) {
      using namespace std::chrono_literals;
      const auto deadline = std::chrono::steady_clock::now() + 3s;
      while (!done()) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        server->processPendingEvent();
        client.processPendingEvents();
        std::this_thread::sleep_for(1ms);
      }
    };
    NmSavedConnections saved(client);
    bool loaded = false;
    saved.refresh([&] { loaded = true; });
    waitFor([&] { return loaded; });
    TEST_CHECK(saved.snapshot().profiles.size() == 1);
    const auto& original = saved.snapshot().profiles.at("abc");
    TEST_CHECK(original.profile.version == 9);
    auto updated = original.profile;
    updated.priority = 12;
    updated.ipv4.dns = "192.0.2.3";
    settings["ipv4"]["route-metric"] = sdbus::Variant{std::int64_t{17}};
    std::string result;
    const auto defaultTimeout = client.connection().getMethodCallTimeout();
    const auto save = [&](const char* name = "") {
      result.clear();
      updateError = name;
      saved.update(original, updated, [&](const std::string& outcome) { result = outcome; });
      // GetSettings is already in flight. Update2 must outlive the bus default during authorization.
      client.connection().setMethodCallTimeout(std::chrono::microseconds{1});
      waitFor([&] { return !result.empty(); });
      client.connection().setMethodCallTimeout(defaultTimeout);
    };
    const auto expectError = [&](const char* name, const char* outcome) {
      save(name);
      TEST_CHECK(result == outcome && writes == 0);
    };
    expectError("org.freedesktop.NetworkManager.Settings.PermissionDenied", wire::denied);
    expectError("org.freedesktop.NetworkManager.PermissionDenied", wire::denied);
    expectError("org.freedesktop.DBus.Error.AccessDenied", wire::denied);
    expectError("org.freedesktop.NetworkManager.Settings.VersionIdMismatch", wire::stale);
    expectError("org.freedesktop.NetworkManager.Settings.InvalidConnection", wire::failed);
    expectError("org.freedesktop.DBus.Error.NoReply", wire::unconfirmed);
    expectError("org.freedesktop.DBus.Error.Timeout", wire::unconfirmed);
    save();
    TEST_CHECK(result == wire::saved && writes == 1);
    TEST_CHECK(nm_profile::read(settings, 9) == updated);
    TEST_CHECK(settings.at("ipv4").at("route-metric").get<std::int64_t>() == 17);
    save();
    TEST_CHECK(result == wire::stale && writes == 1);
  }

  void editProfile() {
    auto settings = example();
    settings["802-11-wireless-security"]["psk"] = sdbus::Variant{std::string("private-passphrase")};
    auto profile = nm_profile::read(settings, 42);
    TEST_CHECK(profile && profile->name == "Library" && profile->kind == wire::wifi);
    TEST_CHECK(profile->autoconnect && profile->priority == 0 && profile->version == 42);
    TEST_CHECK(profile->ipv4.dns == "192.0.2.1");
    auto change = *profile;
    change.autoconnect = false;
    change.priority = -23;
    change.ipv4 = {wire::manual, "192.0.2.5/24, 192.0.2.8/24", "192.0.2.1", "192.0.2.2, 192.0.2.3"};
    change.ipv6 = {wire::automatic, {}, {}, "2001:db8::1", true};
    TEST_CHECK(nm_profile::apply(settings, *profile, change));
    TEST_CHECK(nm_profile::read(settings, 42) == change);
    TEST_CHECK(settings.at("802-11-wireless-security").at("key-mgmt").get<std::string>() == "wpa-psk");
    TEST_CHECK(settings.at("ipv4").at("route-metric").get<std::int64_t>() == 15);
    TEST_CHECK(!settings.at("ipv4").contains("dns"));
    auto& ipv4 = settings.at("ipv4");
    auto data = ipv4.at("address-data").get<std::vector<VariantMap>>();
    TEST_CHECK(data.size() == 2 && data.front().at("prefix").get<std::uint32_t>() == 24);
    data.front()["label"] = sdbus::Variant{std::string("eth0:0")};
    ipv4["address-data"] = sdbus::Variant{data};
    ipv4["addresses"] = sdbus::Variant{std::vector<std::vector<std::uint32_t>>{}};
    auto next = change;
    next.ipv4.addresses = "192.0.2.5/25";
    next.ipv4.gateway.clear();
    next.ipv6 = {.method = wire::disabled};
    TEST_CHECK(nm_profile::apply(settings, change, next));
    TEST_CHECK(!ipv4.contains("addresses") && !ipv4.contains("gateway"));
    TEST_CHECK(ipv4.at("address-data").get<std::vector<VariantMap>>().front().contains("label"));
    TEST_CHECK(nm_profile::read(settings, 42) == next);

    const wire::Status status{.managed = true, .profiles = {next}, .operation = "operation", .result = wire::saved};
    const nlohmann::json json = status;
    TEST_CHECK(
        json.size() == 4
        && json.contains("managed")
        && json.contains("profiles")
        && json.contains("operation")
        && json.contains("result")
    );
    const auto serialized = json.dump();
    TEST_CHECK(!serialized.contains("key-mgmt") && !serialized.contains("private-passphrase"));
    TEST_CHECK(json.get<wire::Status>() == status);
    const nlohmann::json request = wire::Edit{change, next, "operation"};
    TEST_CHECK(request.get<wire::Edit>().updated == next);
  }

  void rejectInvalidChanges() {
    auto settings = example();
    auto profile = nm_profile::read(settings, 3).value();
    auto updated = profile;
    updated.uuid = "other";
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    updated = profile;
    updated.priority = 1000;
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    updated.priority = 20;
    for (const auto* address :
         {"", "192.0.2.1", "192.0.2.3/33", "192.0.2.3/24,", "2001:db8::1/64", "192.0.2.3/24extra"}) {
      updated.ipv4 = {.method = wire::manual, .addresses = address};
      TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    }
    updated.ipv4 = {.method = wire::automatic, .dns = "1.1.1.1, 2001:db8::1"};
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    updated.ipv4 = {.method = wire::automatic, .dns = std::string("192.0.2.1\0bad", 13)};
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    updated.ipv4 = profile.ipv4;
    updated.ipv6 = {wire::manual, "2001:db8::1/64", "192.0.2.1", {}};
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    updated.ipv6 = {.method = wire::manual, .addresses = "2001:db8::1/129"};
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    TEST_CHECK(nm_profile::read(settings, 3) == profile);
    updated.ipv6 = {wire::manual, "2001:db8::1/64", "2001:db8::2", "2001:db8::3"};
    TEST_CHECK(nm_profile::apply(settings, profile, updated));
    TEST_CHECK(nm_profile::read(settings, 3) == updated);
  }

  void preserveUnsupported() {
    auto settings = example();
    settings["802-11-wireless"]["mode"] = sdbus::Variant{std::string("ap")};
    TEST_CHECK(!nm_profile::read(settings, 1));
    auto& type = settings["connection"]["type"];
    type = sdbus::Variant{std::string("vpn")};
    TEST_CHECK(!nm_profile::read(settings, 1));
    type = sdbus::Variant{std::string("gsm")};
    TEST_CHECK(nm_profile::read(settings, 1)->kind == wire::cellular);
    type = sdbus::Variant{std::string("802-3-ethernet")};
    settings["ipv6"]["method"] = sdbus::Variant{std::string("link-local")};
    auto profile = nm_profile::read(settings, 1).value();
    TEST_CHECK(profile.kind == wire::wired && !wire::editable(profile.ipv6));
    auto updated = profile;
    updated.priority = 8;
    TEST_CHECK(nm_profile::apply(settings, profile, updated));
    TEST_CHECK(nm_profile::read(settings, 1) == updated);
    updated.ipv6.method = wire::automatic;
    TEST_CHECK(!nm_profile::apply(settings, profile, updated));
    settings["connection"]["read-only"] = sdbus::Variant{true};
    TEST_CHECK(!nm_profile::read(settings, 1));
  }

  void enterpriseCertificate() {
    network_enterprise::EnterpriseCredentials credentials;
    credentials.caCertPath = "/etc/café.pem";
    const auto setting = network_enterprise::buildEapSetting(credentials);
    constexpr char expected[] = "file:///etc/café.pem";
    TEST_CHECK(!setting.systemCaCerts);
    TEST_CHECK(setting.caCert.size() == sizeof(expected));
    TEST_CHECK(std::memcmp(setting.caCert.data(), expected, sizeof(expected)) == 0);
  }

  void portal() {
    VariantMap props;
    props["PrimaryConnection"] = sdbus::Variant{sdbus::ObjectPath{"/active/1"}};
    props["ConnectivityCheckUri"] = sdbus::Variant{std::string("http://check.example/test")};
    for (auto state : {0U, 1U, 3U, 4U, 99U}) {
      props["Connectivity"] = sdbus::Variant{state};
      TEST_CHECK(!nm_portal::read(props));
    }
    props["Connectivity"] = sdbus::Variant{2U};
    const auto signIn = nm_portal::read(props);
    TEST_CHECK(signIn && signIn->connection == "/active/1" && signIn->uri == "http://check.example/test");
    props["ConnectivityCheckEnabled"] = sdbus::Variant{false};
    TEST_CHECK(!nm_portal::read(props));
    props["ConnectivityCheckEnabled"] = sdbus::Variant{true};
    for (const auto* uri : {"file:///etc/hosts", "http://", "https://user@example.com", "custom://test", ""}) {
      props["ConnectivityCheckUri"] = sdbus::Variant{std::string(uri)};
      const auto manual = nm_portal::read(props);
      TEST_CHECK(manual && manual->uri.empty());
    }
    props["PrimaryConnection"] = sdbus::Variant{sdbus::ObjectPath{"/"}};
    TEST_CHECK(!nm_portal::read(props));
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--private-bus") {
    auto* broker = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(broker);
    saveOnPrivateBus(g_test_dbus_get_bus_address(broker));
    g_test_dbus_down(broker);
    g_object_unref(broker);
    return 0;
  }
  editProfile();
  rejectInvalidChanges();
  preserveUnsupported();
  enterpriseCertificate();
  portal();
}
