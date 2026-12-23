#include "features/users/accounts.h"
#include "ipc/accounts.h"
#include "render/codecs/codecs.h"
#include "render/codecs/image_encoder.h"
#include "render/core/image_decoder.h"
#include "test_check.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <unistd.h>

namespace {
  using namespace pollen::users;
  namespace wire = pollen::accounts;

  constexpr auto kInterfaces = R"(<node>
    <interface name="org.freedesktop.Accounts">
      <method name="ListCachedUsers"><arg type="ao" direction="out"/></method>
      <method name="FindUserById"><arg type="x"/><arg type="o" direction="out"/></method>
      <method name="CreateUser"><arg type="s"/><arg type="s"/><arg type="i"/><arg type="o" direction="out"/></method>
      <method name="DeleteUser"><arg type="x"/><arg type="b"/></method>
    </interface>
    <interface name="org.freedesktop.Accounts.User">
      <property name="Uid" type="t" access="read"/>
      <property name="UserName" type="s" access="read"/>
      <property name="RealName" type="s" access="read"/>
      <property name="IconFile" type="s" access="read"/>
      <property name="AccountType" type="i" access="read"/>
      <property name="Locked" type="b" access="read"/>
      <property name="SystemAccount" type="b" access="read"/>
      <property name="LocalAccount" type="b" access="read"/>
      <method name="SetRealName"><arg type="s"/></method>
      <method name="SetAccountType"><arg type="i"/></method>
      <method name="SetPassword"><arg type="s"/><arg type="s"/></method>
      <method name="SetIconFile"><arg type="s"/></method>
    </interface>
  </node>)";

  constexpr auto kSample = "test-only fixture passphrase";
  struct Service {
    List people{
        {getuid() ? getuid() : 1024, "/Self", "alex", {"Alex Jones", {}}, Role::Administrator, false},
        {getuid() + 2000, "/Other", "sam", {"Sam", {}}, Role::Standard, false},
        {getuid() + 3000, "/System", "daemon", {"Daemon", {}}, Role::Administrator, false},
        {getuid() + 4000, "/Remote", "remote", {"Remote", {}}, Role::Administrator, false},
        {0, "/Root", "root", {"Root", {}}, Role::Administrator, false},
        {getuid() + 5000, "/New", "new", {"New", {}}, Role::Standard, true}
    };
    bool created = false;
    int passwords = 0, deletes = 0;
    std::string deny, icon;
    User& user(const char* object) {
      auto it = std::ranges::find(people, object, &User::path);
      TEST_CHECK(it != people.end());
      return *it;
    }
  };

  GVariant*
  property(GDBusConnection*, const char*, const char* object, const char*, const char* key, GError**, gpointer data) {
    auto& user = static_cast<Service*>(data)->user(object);
    const std::string_view name = key;
    if (name == wire::uid) {
      return g_variant_new_uint64(user.id);
    }
    if (name == "UserName") {
      return g_variant_new_string(user.login.c_str());
    }
    if (name == "RealName") {
      return g_variant_new_string(user.profile.name.c_str());
    }
    if (name == wire::iconFile) {
      return g_variant_new_string(user.profile.picture.c_str());
    }
    if (name == "AccountType") {
      return g_variant_new_int32(static_cast<int>(user.role));
    }
    if (name == "Locked") {
      return g_variant_new_boolean(user.locked);
    }
    if (name == "SystemAccount") {
      return g_variant_new_boolean(user.path == "/System");
    }
    TEST_CHECK(name == "LocalAccount");
    return g_variant_new_boolean(user.path != "/Remote");
  }

  void method(
      GDBusConnection*, const char*, const char* object, const char*, const char* key, GVariant* args,
      GDBusMethodInvocation* invocation, gpointer data
  ) {
    auto& service = *static_cast<Service*>(data);
    const std::string_view name = key;
    if (name == "ListCachedUsers") {
      GVariantBuilder objects;
      g_variant_builder_init(&objects, G_VARIANT_TYPE("ao"));
      for (const auto& person : service.people) {
        if (person.path != "/New" || service.created) {
          g_variant_builder_add(&objects, "o", person.path.c_str());
        }
      }
      g_dbus_method_invocation_return_value(invocation, g_variant_new("(ao)", &objects));
      return;
    }
    if (name == wire::findUser) {
      g_dbus_method_invocation_return_value(invocation, g_variant_new("(o)", "/Self"));
      return;
    }
    auto* msg = g_dbus_method_invocation_get_message(invocation);
    TEST_CHECK(g_dbus_message_get_flags(msg) & G_DBUS_MESSAGE_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION);
    if (service.deny == name) {
      g_dbus_method_invocation_return_dbus_error(
          invocation, "org.freedesktop.Accounts.Error.PermissionDenied", "Denied"
      );
      return;
    }
    if (name == "CreateUser") {
      const char* login = nullptr;
      const char* real = nullptr;
      gint32 type = -1;
      g_variant_get(args, "(&s&si)", &login, &real, &type);
      service.created = true;
      auto& user = service.user("/New");
      user.login = login;
      user.profile.name = real;
      user.role = static_cast<Role>(type);
      user.locked = true;
      g_dbus_method_invocation_return_value(invocation, g_variant_new("(o)", user.path.c_str()));
      return;
    }
    if (name == "DeleteUser") {
      gint64 id = 0;
      gboolean removeFiles = true;
      g_variant_get(args, "(xb)", &id, &removeFiles);
      TEST_CHECK(id == static_cast<gint64>(service.user("/Other").id) && !removeFiles);
      ++service.deletes;
    } else {
      auto& user = service.user(object);
      const char* value = nullptr;
      if (name == "SetRealName") {
        g_variant_get(args, "(&s)", &value);
        user.profile.name = value;
      } else if (name == "SetAccountType") {
        gint32 type = -1;
        g_variant_get(args, "(i)", &type);
        user.role = static_cast<Role>(type);
      } else if (name == wire::setIcon) {
        g_variant_get(args, "(&s)", &value);
        service.icon = value;
        const auto image = loadImageFile(service.icon);
        TEST_CHECK(image && image->width == image->height && image->width <= 384);
      } else {
        TEST_CHECK(name == "SetPassword");
        const char* hint = nullptr;
        g_variant_get(args, "(&s&s)", &value, &hint);
        TEST_CHECK(value[0] == '$' && !std::string_view(value).contains(kSample) && !*hint);
        user.locked = false;
        ++service.passwords;
      }
    }
    g_dbus_method_invocation_return_value(invocation, nullptr);
  }

  auto call(auto fn) {
    using namespace std::chrono_literals;
    auto reply = std::async(std::launch::async, std::move(fn));
    while (reply.wait_for(1ms) != std::future_status::ready) {
      g_main_context_iteration(nullptr, false);
    }
    return reply.get();
  }

  auto write(Request request) {
    return call([&] { return pollen::users::apply(std::move(request), nullptr); });
  }

  void run(const std::string& cache) {
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    TEST_CHECK(bus);
    g_autoptr(GVariant) name = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", wire::service, 4U), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr
    );
    TEST_CHECK(name);
    guint32 owner = 0;
    g_variant_get(name, "(u)", &owner);
    TEST_CHECK(owner == 1);
    Service service;
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(kInterfaces, nullptr);
    TEST_CHECK(node);
    constexpr GDBusInterfaceVTable handlers{.method_call = method, .get_property = property, .set_property = nullptr};
    std::vector<guint> ids;
    auto publish = [&](const char* path, int iface) {
      auto id =
          g_dbus_connection_register_object(bus, path, node->interfaces[iface], &handlers, &service, nullptr, nullptr);
      TEST_CHECK(id);
      ids.push_back(id);
    };
    publish(wire::path, 0);
    for (const auto& person : service.people) {
      publish(person.path.c_str(), 1);
    }
    auto list = call([] { return listUsers(nullptr); });
    TEST_CHECK(list && list->size() == 2);
    auto& self = service.user("/Self");
    auto& other = service.user("/Other");
    TEST_CHECK(list->front() == self && list->back() == other);
    TEST_CHECK(write(Edit{self, Role::Standard}).error() == Error::Protected);
    TEST_CHECK(write(Edit{self, Remove{}}).error() == Error::Protected);
    TEST_CHECK(write(Edit{service.user("/Remote"), Remove{}}).error() == Error::Changed);
    TEST_CHECK(write(Edit{other, Role::Administrator}));
    TEST_CHECK(other.role == Role::Administrator);
    if (getuid()) {
      TEST_CHECK(write(Edit{self, Remove{}}).error() == Error::Protected);
      TEST_CHECK(call([] { return readProfile(); }) == self.profile);
    }
    other.locked = true;
    TEST_CHECK(write(Edit{self, Role::Standard}).error() == Error::Protected);
    other.locked = false;
    TEST_CHECK(write(Edit{self, Rename{"Jordan"}}));
    TEST_CHECK(self.profile.name == "Jordan");
    TEST_CHECK(write(Edit{list->front(), Rename{"Outdated"}}).error() == Error::Changed);
    service.deny = "SetRealName";
    TEST_CHECK(write(Edit{self, Rename{"Denied"}}).error() == Error::Denied);
    TEST_CHECK(self.profile.name == "Jordan");
    service.deny.clear();
    TEST_CHECK(write(Edit{self, Rename{"bad:name"}}).error() == Error::Name);
    TEST_CHECK(write(Edit{self, Password("")}).error() == Error::Password);
    TEST_CHECK(write(Edit{self, Password(std::string(4096, 'a'))}).error() == Error::Password);
    TEST_CHECK(write(Edit{self, Password(kSample)}));
    TEST_CHECK(write(Create{"-invalid", "New", Role::Standard, Password(kSample)}).error() == Error::Login);
    TEST_CHECK(!service.created && service.passwords == 1);
    TEST_CHECK(write(Create{"new", "New User", Role::Standard, Password(kSample)}));
    TEST_CHECK(service.created && service.passwords == 2 && !service.user("/New").locked);
    service.deny = "SetPassword";
    TEST_CHECK(write(Create{"guest", "Guest", Role::Administrator, Password(kSample)}).error() == Error::Incomplete);
    TEST_CHECK(service.user("/New").locked && service.deletes == 0);
    service.deny.clear();
    TEST_CHECK(write(Edit{service.user("/New"), Password(kSample)}));
    TEST_CHECK(!service.user("/New").locked && service.passwords == 3);
    const auto file = cache + "/original.png";
    TEST_CHECK(write(Edit{self, Picture{file}}).error() == Error::Picture);
    const auto png = encodePng(std::vector<std::uint8_t>(800 * 450 * 4, 255).data(), 800, 450);
    TEST_CHECK(!png.empty());
    TEST_CHECK(g_file_set_contents(
        file.c_str(), reinterpret_cast<const char*>(png.data()), static_cast<gssize>(png.size()), nullptr
    ));
    service.deny = wire::setIcon;
    TEST_CHECK(write(Edit{self, Picture{file}}).error() == Error::Denied);
    TEST_CHECK(service.icon.empty() && g_file_test(file.c_str(), G_FILE_TEST_EXISTS));
    service.deny.clear();
    TEST_CHECK(write(Edit{self, Picture{file}}));
    TEST_CHECK(!service.icon.empty() && file != service.icon && !g_file_test(service.icon.c_str(), G_FILE_TEST_EXISTS));
    TEST_CHECK(g_unlink(file.c_str()) == 0);
    auto stale = other;
    other.login = "replacement";
    TEST_CHECK(write(Edit{stale, Remove{}}).error() == Error::Changed && service.deletes == 0);
    TEST_CHECK(write(Edit{other, Remove{}}) && service.deletes == 1);
    for (auto id : ids) {
      g_dbus_connection_unregister_object(bus, id);
    }
    TEST_CHECK(call([] { return listUsers(nullptr); }).error() == Error::Unavailable);
  }
} // namespace

int main() {
  g_autofree char* cache = g_dir_make_tmp("pollen-users-test-XXXXXX", nullptr);
  TEST_CHECK(cache && g_setenv("XDG_CACHE_HOME", cache, true) && g_setenv("HOME", cache, true));
  auto* broker = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(broker);
  const auto* address = g_test_dbus_get_bus_address(broker);
  TEST_CHECK(address && *address && g_setenv("DBUS_SYSTEM_BUS_ADDRESS", address, true));
  codecs::installImageDecoder();
  run(cache);
  g_test_dbus_down(broker);
  g_object_unref(broker);
  TEST_CHECK(g_rmdir(cache) == 0);
}
