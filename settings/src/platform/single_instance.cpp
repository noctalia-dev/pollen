#include "platform/single_instance.h"

#include "core/deferred_call.h"
#include "core/log.h"

#include <algorithm>
#include <gio/gio.h>

namespace pollen {
  namespace {
    constexpr Logger kLog("single-instance");
    constexpr auto kPageAction = "page";
    constexpr auto kIntrospection = R"(<node><interface name="org.freedesktop.Application">
  <method name="Activate"><arg type="a{sv}" direction="in"/></method>
  <method name="ActivateAction">
    <arg type="s" direction="in"/><arg type="av" direction="in"/><arg type="a{sv}" direction="in"/>
  </method>
</interface></node>)";
    // org.freedesktop.DBus.RequestName flags and replies.
    constexpr guint32 kDoNotQueue = 4, kPrimaryOwner = 1, kAlreadyOwner = 4;

    std::string tokenFrom(GVariant* platformData) {
      const char* token = nullptr;
      if (g_variant_lookup(platformData, "activation-token", "&s", &token)
          || g_variant_lookup(platformData, "desktop-startup-id", "&s", &token)) {
        return token;
      }
      return {};
    }

    // Runs on the bus thread; the window is only touched from the main loop.
    void methodCall(
        GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method, GVariant* parameters,
        GDBusMethodInvocation* invocation, gpointer userData
    ) {
      std::string page, token;
      if (g_strcmp0(method, "Activate") == 0) {
        g_autoptr(GVariant) data = g_variant_get_child_value(parameters, 0);
        token = tokenFrom(data);
      } else {
        const char* action = nullptr;
        g_autoptr(GVariant) values = nullptr;
        g_autoptr(GVariant) data = nullptr;
        g_variant_get(parameters, "(&s@av@a{sv})", &action, &values, &data);
        g_autoptr(GVariant) value = g_variant_n_children(values) == 1 ? g_variant_get_child_value(values, 0) : nullptr;
        g_autoptr(GVariant) inner = value ? g_variant_get_variant(value) : nullptr;
        if (g_strcmp0(action, kPageAction) != 0 || !inner || !g_variant_is_of_type(inner, G_VARIANT_TYPE_STRING)) {
          g_dbus_method_invocation_return_error(
              invocation, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED, "Unknown action '%s'", action
          );
          return;
        }
        page = g_variant_get_string(inner, nullptr);
        token = tokenFrom(data);
      }
      auto* self = static_cast<SingleInstance*>(userData);
      DeferredCall::callLater([self, page = std::move(page), token = std::move(token)] {
        if (self->onActivate) {
          self->onActivate(page, token);
        }
      });
      g_dbus_method_invocation_return_value(invocation, nullptr);
    }
  } // namespace

  SingleInstance::~SingleInstance() {
    if (m_registration != 0) {
      g_dbus_connection_unregister_object(m_bus, m_registration);
    }
    if (m_thread.joinable()) {
      m_stop = true;
      g_main_context_wakeup(m_context);
      m_thread.join();
    }
    if (m_context) {
      g_main_context_unref(m_context);
    }
    if (m_bus) {
      g_object_unref(m_bus);
    }
  }

  bool SingleInstance::claim(const std::string& appId, const std::string& page, const std::string& token) {
    g_autoptr(GError) error = nullptr;
    m_bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!m_bus) {
      kLog.warn("No session bus, running without a single instance: {}", error->message);
      return true;
    }
    std::string path = "/" + appId;
    std::ranges::replace(path, '.', '/');
    static GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kIntrospection, nullptr);
    static const GDBusInterfaceVTable vtable{
        .method_call = methodCall, .get_property = nullptr, .set_property = nullptr
    };
    // Calls are dispatched in the context that is thread-default while registering.
    m_context = g_main_context_new();
    g_main_context_push_thread_default(m_context);
    m_registration =
        g_dbus_connection_register_object(m_bus, path.c_str(), node->interfaces[0], &vtable, this, nullptr, &error);
    g_main_context_pop_thread_default(m_context);
    if (m_registration == 0) {
      kLog.warn("Cannot export {}: {}", path, error->message);
      return true;
    }
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
        m_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", appId.c_str(), kDoNotQueue), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
        &error
    );
    if (!reply) {
      kLog.warn("Cannot own {}: {}", appId, error->message);
      return true;
    }
    guint32 result = 0;
    g_variant_get(reply, "(u)", &result);
    if (result == kPrimaryOwner || result == kAlreadyOwner) {
      m_thread = std::thread([this] {
        g_main_context_push_thread_default(m_context);
        while (!m_stop) {
          g_main_context_iteration(m_context, TRUE);
        }
        g_main_context_pop_thread_default(m_context);
      });
      return true;
    }

    GVariantBuilder data;
    g_variant_builder_init(&data, G_VARIANT_TYPE_VARDICT);
    if (!token.empty()) {
      g_variant_builder_add(&data, "{sv}", "activation-token", g_variant_new_string(token.c_str()));
      g_variant_builder_add(&data, "{sv}", "desktop-startup-id", g_variant_new_string(token.c_str()));
    }
    GVariant* args = nullptr;
    if (page.empty()) {
      args = g_variant_new("(a{sv})", &data);
    } else {
      GVariant* value = g_variant_new_variant(g_variant_new_string(page.c_str()));
      args = g_variant_new("(s@ava{sv})", kPageAction, g_variant_new_array(G_VARIANT_TYPE_VARIANT, &value, 1), &data);
    }
    g_autoptr(GVariant) forwarded = g_dbus_connection_call_sync(
        m_bus, appId.c_str(), path.c_str(), "org.freedesktop.Application", page.empty() ? "Activate" : "ActivateAction",
        args, nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error
    );
    if (!forwarded) {
      // The running instance is stuck; opening a second window beats opening none.
      kLog.warn("Running instance did not answer, opening another window: {}", error->message);
      return true;
    }
    return false;
  }
} // namespace pollen
