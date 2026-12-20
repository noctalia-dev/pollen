#include "core/files/file_chooser.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "util/string_utils.h"

#include <algorithm>
#include <gio/gio.h>

namespace {
  constexpr Logger kLog("file-chooser");
  constexpr auto kPortal = "org.freedesktop.portal.Desktop";
  constexpr auto kRequest = "org.freedesktop.portal.Request";

  GVariant* arguments(const FileChooser::Options& options, const char* token) {
    GVariantBuilder dict;
    g_variant_builder_init(&dict, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&dict, "{sv}", "handle_token", g_variant_new_string(token));
    if (options.startDirectory.is_absolute()) {
      g_variant_builder_add(&dict, "{sv}", "current_folder", g_variant_new_bytestring(options.startDirectory.c_str()));
    }
    if (options.directory) {
      g_variant_builder_add(&dict, "{sv}", "directory", g_variant_new_boolean(true));
    } else if (!options.extensions.empty()) {
      GVariantBuilder patterns;
      g_variant_builder_init(&patterns, G_VARIANT_TYPE("a(us)"));
      for (const auto& extension : options.extensions) {
        std::string glob = "*";
        for (const char c : extension) {
          if (g_ascii_isalpha(c)) {
            glob += {'[', g_ascii_tolower(c), g_ascii_toupper(c), ']'};
          } else {
            glob += c;
          }
        }
        g_variant_builder_add(&patterns, "(us)", 0U, glob.c_str());
      }
      GVariantBuilder filters;
      g_variant_builder_init(&filters, G_VARIANT_TYPE("a(sa(us))"));
      g_variant_builder_add(&filters, "(sa(us))", options.title.c_str(), &patterns);
      g_variant_builder_add(&dict, "{sv}", "filters", g_variant_builder_end(&filters));
    }
    return g_variant_new("(ssa{sv})", "", options.title.c_str(), &dict);
  }

  FileChooser::Result selection(GVariant* response, const FileChooser::Options& options) {
    if (!response || !g_variant_is_of_type(response, G_VARIANT_TYPE("(ua{sv})"))) {
      return {};
    }
    guint status = 0;
    g_autoptr(GVariant) results = nullptr;
    g_variant_get(response, "(u@a{sv})", &status, &results);
    if (status == 1) {
      return {.status = FileChooser::Status::Cancelled};
    }
    g_auto(GStrv) uris = nullptr;
    if (status != 0 || !g_variant_lookup(results, "uris", "^as", &uris) || !uris[0]) {
      return {};
    }
    g_autoptr(GFile) file = g_file_new_for_uri(uris[0]);
    g_autofree char* local = g_file_get_path(file);
    if (!local || !g_utf8_validate(local, -1, nullptr)) {
      return {};
    }
    const std::filesystem::path path(local);
    std::error_code ec;
    if (options.directory ? !std::filesystem::is_directory(path, ec) : !std::filesystem::is_regular_file(path, ec)) {
      return {};
    }
    if (!options.extensions.empty()
        && !std::ranges::contains(options.extensions, StringUtils::toLower(path.extension().string()))) {
      return {};
    }
    return {FileChooser::Status::Selected, path};
  }

  struct Reply {
    GVariant* response = nullptr;
    bool stopped = false;
  };

  FileChooser::Result choose(const FileChooser::Options& options, const std::stop_token& stop) {
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GMainContextPusher) scope = g_main_context_pusher_new(context);
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    const std::stop_callback stopRequest(stop, [&] {
      g_cancellable_cancel(cancel);
      g_main_context_wakeup(context);
    });
    g_autoptr(GError) error = nullptr;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, cancel, &error);
    if (!bus) {
      kLog.warn("Session bus unavailable: {}", error->message);
      return {};
    }
    g_autofree char* token = g_uuid_string_random();
    g_strdelimit(token, "-", '_');
    std::string sender = g_dbus_connection_get_unique_name(bus) + 1;
    std::ranges::replace(sender, '.', '_');
    const std::string expected = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    Reply reply;
    const auto subscribe = [&](const char* path) {
      return g_dbus_connection_signal_subscribe(
          bus, kPortal, kRequest, "Response", path, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
          [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* params, gpointer data) {
            auto& state = *static_cast<Reply*>(data);
            if (!state.response) {
              state.response = g_variant_ref(params);
            }
          },
          &reply, nullptr
      );
    };
    // Subscribe before OpenFile so an immediate response cannot race the reply.
    auto subscription = subscribe(expected.c_str());
    g_autoptr(GVariant) handle = g_dbus_connection_call_sync(
        bus, kPortal, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", "OpenFile",
        arguments(options, token), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, -1, cancel, &error
    );
    if (handle) {
      const char* path = nullptr;
      g_variant_get(handle, "(&o)", &path);
      if (expected != path) {
        g_dbus_connection_signal_unsubscribe(bus, subscription);
        subscription = subscribe(path);
      }
      const auto watch = g_bus_watch_name_on_connection(
          bus, kPortal, G_BUS_NAME_WATCHER_FLAGS_NONE, nullptr,
          [](GDBusConnection*, const char*, gpointer data) { static_cast<Reply*>(data)->stopped = true; }, &reply,
          nullptr
      );
      while (!reply.response && !reply.stopped && !stop.stop_requested()) {
        g_main_context_iteration(context, true);
      }
      g_bus_unwatch_name(watch);
      if (stop.stop_requested() && !reply.response) {
        g_dbus_connection_call(
            bus, kPortal, path, kRequest, "Close", nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr,
            nullptr
        );
      }
    } else if (!stop.stop_requested()) {
      kLog.warn("Could not open the file chooser: {}", error->message);
    }
    g_dbus_connection_signal_unsubscribe(bus, subscription);
    g_autoptr(GVariant) response = reply.response;
    return selection(response, options);
  }
} // namespace

FileChooser::~FileChooser() { cancel(); }

void FileChooser::cancel() {
  m_complete.reset();
  m_worker = {};
}

void FileChooser::open(Options options, std::function<void(Result)> complete) {
  cancel();
  m_complete = std::make_shared<std::function<void(Result)>>(std::move(complete));
  m_worker =
      std::jthread([options = std::move(options), pending = std::weak_ptr(m_complete)](const std::stop_token& stop) {
        auto result = choose(options, stop);
        if (!stop.stop_requested()) {
          DeferredCall::callLater([pending, result = std::move(result)] mutable {
            if (auto callback = pending.lock()) {
              (*callback)(std::move(result));
            }
          });
        }
      });
}
