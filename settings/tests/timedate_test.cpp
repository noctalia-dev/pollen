#include "features/time/timedate.h"
#include "test_check.h"

#include <chrono>
#include <future>
#include <gio/gio.h>

namespace {
  using namespace pollen::timedate;

  void localTimes() {
    TEST_CHECK(timestamp({"UTC", "1970-01-02", "00:01"}) == 86460000000LL);
    TEST_CHECK(timestamp({"UTC", "2024-02-29", "13:45"}));
    TEST_CHECK(timestamp({"UTC", "2025-02-29", "13:45"}).error() == Error::Date);
    TEST_CHECK(timestamp({"UTC", "2024-02-29", "25:00"}).error() == Error::Time);
    TEST_CHECK(timestamp({"UTC", "2024-01-01", "09:6a"}).error() == Error::Time);
    TEST_CHECK(timestamp({"UTC", "2024-13-01", "00:00"}).error() == Error::Date);
    TEST_CHECK(timestamp({"UTC", "1969-12-31", "23:59"}).error() == Error::Date);
    TEST_CHECK(timestamp({"Unknown/Zone", "2024-01-01", "01:00"}).error() == Error::Zone);
    const auto utc = now("UTC");
    TEST_CHECK(utc && utc->date.size() == 10 && utc->time.size() == 5 && utc->offset == "UTC+00:00");
    // Explicit transition rules keep this test independent of the host's zoneinfo installation.
    constexpr auto centralEurope = "CET-1CEST,M3.5.0,M10.5.0/3";
    TEST_CHECK(timestamp({centralEurope, "2026-03-29", "02:30"}).error() == Error::Skipped);
    TEST_CHECK(timestamp({centralEurope, "2026-10-25", "02:30"}).error() == Error::Ambiguous);
    TEST_CHECK(timestamp({centralEurope, "2026-07-01", "14:00"}) == timestamp({"UTC", "2026-07-01", "12:00"}));
    TEST_CHECK(timestamp({centralEurope, "2026-01-01", "14:00"}) == timestamp({"UTC", "2026-01-01", "13:00"}));
    const std::vector<std::string> zones{"America/New_York", "Europe/Berlin", "UTC"};
    TEST_CHECK(matches(zones, "york new") == std::vector<std::string>{"America/New_York"});
    TEST_CHECK(matches(zones, "new_york") == std::vector<std::string>{"America/New_York"});
    TEST_CHECK(matches(zones, "europe/berlin") == std::vector<std::string>{"Europe/Berlin"});
    TEST_CHECK(matches(zones, "london").empty());
    TEST_CHECK(matches(zones, "") == zones);
  }

  struct FakeClock {
    std::string zone = "UTC";
    bool canSync = true, automatic = true, synchronized = false, deny = false;
    gint64 time = 0;
    int writes = 0;
  };

  constexpr auto kInterface = R"(<node><interface name="org.freedesktop.timedate1">
    <property name="Timezone" type="s" access="read"/>
    <property name="CanNTP" type="b" access="read"/>
    <property name="NTP" type="b" access="read"/>
    <property name="NTPSynchronized" type="b" access="read"/>
    <method name="ListTimezones"><arg type="as" direction="out"/></method>
    <method name="SetNTP"><arg type="b"/><arg type="b"/></method>
    <method name="SetTime"><arg type="x"/><arg type="b"/><arg type="b"/></method>
    <method name="SetTimezone"><arg type="s"/><arg type="b"/></method>
  </interface></node>)";

  GVariant*
  property(GDBusConnection*, const char*, const char*, const char*, const char* name, GError**, gpointer data) {
    auto& clock = *static_cast<FakeClock*>(data);
    const std::string_view key = name;
    if (key == "Timezone") {
      return g_variant_new_string(clock.zone.c_str());
    }
    if (key == "CanNTP") {
      return g_variant_new_boolean(clock.canSync);
    }
    return g_variant_new_boolean(key == "NTP" ? clock.automatic : clock.synchronized);
  }

  void method(
      GDBusConnection*, const char*, const char*, const char*, const char* name, GVariant* args,
      GDBusMethodInvocation* invocation, gpointer data
  ) {
    auto& clock = *static_cast<FakeClock*>(data);
    std::string_view key = name;
    const auto flags = g_dbus_message_get_flags(g_dbus_method_invocation_get_message(invocation));
    if (key == "ListTimezones") {
      TEST_CHECK(!(flags & G_DBUS_MESSAGE_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION));
      const char* zones[] = {"UTC", "Europe/Berlin", nullptr};
      g_dbus_method_invocation_return_value(invocation, g_variant_new("(^as)", zones));
      return;
    }
    TEST_CHECK(flags & G_DBUS_MESSAGE_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION);
    if (clock.deny) {
      g_dbus_method_invocation_return_error_literal(invocation, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED, "denied");
      return;
    }
    ++clock.writes;
    gboolean interactive = false;
    if (key == "SetTime") {
      gboolean relative = true;
      g_variant_get(args, "(xbb)", &clock.time, &relative, &interactive);
      TEST_CHECK(!relative && !clock.automatic);
    } else if (key == "SetNTP") {
      gboolean enabled = false;
      g_variant_get(args, "(bb)", &enabled, &interactive);
      clock.automatic = enabled;
    } else {
      TEST_CHECK(key == "SetTimezone");
      const char* zone = nullptr;
      g_variant_get(args, "(&sb)", &zone, &interactive);
      clock.zone = zone;
    }
    TEST_CHECK(interactive);
    g_dbus_method_invocation_return_value(invocation, nullptr);
  }

  auto call(Request request) {
    using namespace std::chrono_literals;
    auto reply = std::async(std::launch::async, [&] { return run(request, nullptr); });
    while (reply.wait_for(1ms) != std::future_status::ready) {
      g_main_context_iteration(nullptr, false);
    }
    return reply.get();
  }

  void fakeService() {
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    TEST_CHECK(bus);
    g_autoptr(GVariant) name = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", service, 4U), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr
    );
    TEST_CHECK(name);
    guint32 owner = 0;
    g_variant_get(name, "(u)", &owner);
    TEST_CHECK(owner == 1);
    FakeClock clock;
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(kInterface, nullptr);
    constexpr GDBusInterfaceVTable handlers{.method_call = method, .get_property = property, .set_property = nullptr};
    const auto id =
        g_dbus_connection_register_object(bus, path, node->interfaces[0], &handlers, &clock, nullptr, nullptr);
    TEST_CHECK(id);
    auto snapshot = call(Inspect{true});
    TEST_CHECK(snapshot && snapshot->state.sync == Sync::Waiting && snapshot->state.zone == "UTC");
    TEST_CHECK(snapshot->zones && snapshot->zones->size() == 2 && snapshot->zones->front() == "Europe/Berlin");
    clock.synchronized = true;
    TEST_CHECK(call(Inspect{false})->state.sync == Sync::Synchronized);
    const SetTime manual{"UTC", "1970-01-02", "00:01"};
    TEST_CHECK(call(manual).error() == Error::Changed && clock.writes == 0);
    TEST_CHECK(call(SetSync{false})->state.sync == Sync::Manual);
    TEST_CHECK(call(manual) && clock.time == 86460000000LL);
    TEST_CHECK(call(SetZone{"Invalid"}).error() == Error::Zone);
    TEST_CHECK(call(SetZone{"Europe/Berlin"})->state.zone == "Europe/Berlin");
    TEST_CHECK(call(manual).error() == Error::Changed && clock.writes == 3);
    clock.canSync = false;
    TEST_CHECK(call(Inspect{false})->state.sync == Sync::Unavailable);
    TEST_CHECK(call(SetSync{true}).error() == Error::Unavailable);
    clock.deny = true;
    TEST_CHECK(call(SetZone{"UTC"}).error() == Error::Denied && clock.writes == 3);
    g_dbus_connection_unregister_object(bus, id);
    TEST_CHECK(call(Inspect{true}).error() == Error::Unavailable);
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--private-bus") {
    auto* broker = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(broker);
    const auto* address = g_test_dbus_get_bus_address(broker);
    TEST_CHECK(address && *address && g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, true));
    fakeService();
    g_test_dbus_down(broker);
    g_object_unref(broker);
  } else {
    localTimes();
  }
}
