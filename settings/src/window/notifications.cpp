#include "window/notifications.h"

#include "core/deferred_call.h"

#include <gio/gio.h>
#include <utility>

namespace pollen {
  namespace {
    constexpr auto service = "org.freedesktop.Notifications";
    constexpr auto path = "/org/freedesktop/Notifications";

    guint32
    notify(GDBusConnection* bus, guint32 previous, Notice kind, const std::string& title, const std::string& message) {
      const bool quiet = kind == Notice::Info || kind == Notice::Success;
      GVariantBuilder hints;
      g_variant_builder_init(&hints, G_VARIANT_TYPE_VARDICT);
      g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string(settingsAppId));
      g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(quiet ? 0 : 1));
      g_variant_builder_add(&hints, "{sv}", "transient", g_variant_new_boolean(kind != Notice::Error));
      g_autofree char* body = g_markup_escape_text(message.c_str(), -1);
      g_autoptr(GVariant) result = g_dbus_connection_call_sync(
          bus, service, path, service, "Notify",
          g_variant_new(
              "(susssasa{sv}i)", "Pollen Settings", previous, settingsAppId, title.c_str(), body, nullptr, &hints, -1
          ),
          G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 750, nullptr, nullptr
      );
      guint32 id = 0;
      if (result) {
        g_variant_get(result, "(u)", &id);
      }
      return id;
    }
  } // namespace

  void Notifications::send(Notice kind, std::string title, std::string message, std::function<void()> fallback) {
    // A newer notice or a closed editor invalidates any queued fallback.
    m_fallback = fallback ? std::make_shared<std::function<void()>>(std::move(fallback)) : nullptr;
    {
      std::scoped_lock lock(m_mutex);
      m_pending = Request{kind, std::move(title), std::move(message), m_fallback};
    }
    if (!m_worker.joinable()) {
      m_worker = std::jthread([this](const std::stop_token& stop) { deliver(stop); });
    }
    m_ready.notify_one();
  }

  void Notifications::deliver(const std::stop_token& stop) {
    // Never wait on the notification daemon in the keyboard or render loop.
    g_autoptr(GDBusConnection) bus = nullptr;
    guint32 previous = 0;
    for (;;) {
      std::unique_lock lock(m_mutex);
      if (!m_ready.wait(lock, stop, [this] { return m_pending.has_value(); })) {
        return;
      }
      auto request = std::move(*m_pending);
      m_pending.reset();
      lock.unlock();
      if (!bus || g_dbus_connection_is_closed(bus)) {
        g_clear_object(&bus);
        bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (bus) {
          g_dbus_connection_set_exit_on_close(bus, false);
        }
        previous = 0;
      }
      previous = bus ? notify(bus, previous, request.kind, request.title, request.message) : 0;
      if (!previous && !request.fallback.expired()) {
        DeferredCall::callLater([fallback = request.fallback] {
          if (auto callback = fallback.lock()) {
            (*callback)();
          }
        });
      }
    }
  }
} // namespace pollen
