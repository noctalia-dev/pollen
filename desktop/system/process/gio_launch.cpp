#include "system/process/gio_launch.h"

#include "core/log.h"
#include "system/process/application_scope.h"
#include "theme/qt_environment.h"

#include <gio/gdesktopappinfo.h>
#include <ranges>
#include <unistd.h>
#include <vector>

namespace {
  constexpr Logger kLog("gio-launch");

  struct BrowserLaunchContext {
    GAppLaunchContext parent;
    char* activationToken;
  };

  struct BrowserLaunchContextClass {
    GAppLaunchContextClass parent;
  };

  G_DEFINE_TYPE(BrowserLaunchContext, browser_launch_context, G_TYPE_APP_LAUNCH_CONTEXT)

  void browser_launch_context_init(BrowserLaunchContext* self) { self->activationToken = nullptr; }

  void browser_launch_context_class_init(BrowserLaunchContextClass* klass) {
    G_APP_LAUNCH_CONTEXT_CLASS(klass)->get_startup_notify_id = [](GAppLaunchContext* context, GAppInfo*,
                                                                  GList*) -> char* {
      return g_strdup(reinterpret_cast<BrowserLaunchContext*>(context)->activationToken);
    };
    G_OBJECT_CLASS(klass)->finalize = [](GObject* object) {
      g_free(reinterpret_cast<BrowserLaunchContext*>(object)->activationToken);
      G_OBJECT_CLASS(browser_launch_context_parent_class)->finalize(object);
    };
  }

  GAppLaunchContext* createLaunchContext(const std::string& activationToken) {
    auto* context = static_cast<BrowserLaunchContext*>(g_object_new(browser_launch_context_get_type(), nullptr));
    auto* launchContext = G_APP_LAUNCH_CONTEXT(context);
    pollen::desktop::theme::applyQtEnvironment(launchContext);
    g_app_launch_context_unsetenv(launchContext, "XDG_ACTIVATION_TOKEN");
    g_app_launch_context_unsetenv(launchContext, "DESKTOP_STARTUP_ID");
    if (!activationToken.empty()) {
      context->activationToken = g_strdup(activationToken.c_str());
      g_app_launch_context_setenv(launchContext, "XDG_ACTIVATION_TOKEN", activationToken.c_str());
      g_app_launch_context_setenv(launchContext, "DESKTOP_STARTUP_ID", activationToken.c_str());
    }

    return launchContext;
  }

  bool open(GAppInfo* app, std::span<const std::string> uris, GAppLaunchContext* context, GError** error) {
    if (!app) {
      return g_app_info_launch_default_for_uri(uris.front().c_str(), context, error);
    }
    if (uris.empty()) {
      return g_app_info_launch(app, nullptr, context, error);
    }
    g_autoptr(GList) locations = nullptr;
    for (const auto& uri : std::views::reverse(uris)) {
      locations = g_list_prepend(locations, const_cast<char*>(uri.c_str()));
    }
    return g_app_info_launch_uris(app, locations, context, error);
  }
} // namespace

namespace process::gio {
  bool launch(GAppInfo* app, std::span<const std::string> uris, const std::string& activationToken, GError** error) {
    if (!app && uris.size() != 1) {
      g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Expected one URI for the default handler");
      return false;
    }
    g_autoptr(GAppLaunchContext) context = createLaunchContext(activationToken);
    if (!app_scope::inDesktopService()) {
      return open(app, uris, context, error);
    }

    // GIO reports a PID only after exec, when a file handler may already have forked and exited.
    // Run GIO itself inside the scope so even those children inherit the application lifetime.
    const char* id = app ? g_app_info_get_id(app) : "";
    if (!id || (app && !*id)) {
      g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Missing desktop entry ID");
      return false;
    }
    std::vector<const char*> args{"/proc/self/exe", kOption, id};
    for (const auto& uri : uris) {
      args.push_back(uri.c_str());
    }
    args.push_back(nullptr);
    g_auto(GStrv) env = g_app_launch_context_get_environment(context);
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    g_subprocess_launcher_set_environ(launcher, env);
    g_autoptr(GSubprocess) child = g_subprocess_launcher_spawnv(launcher, args.data(), error);
    return child && g_subprocess_wait_check(child, nullptr, error);
  }

  int runScoped(std::span<char* const> args) {
    if (args.empty()
        || (!*args.front() && args.size() != 2)
        || !app_scope::inDesktopService()
        || !app_scope::start(::getpid())) {
      return 1;
    }
    g_autoptr(GDesktopAppInfo) app = nullptr;
    if (*args.front()) {
      app = g_desktop_app_info_new(args.front());
      if (!app) {
        kLog.warn("Cannot find desktop entry {}", args.front());
        return 1;
      }
    }
    const auto uris = args.subspan(1);
    const char* token = g_getenv("XDG_ACTIVATION_TOKEN");
    g_autoptr(GAppLaunchContext) context = createLaunchContext(token ? token : "");
    g_autoptr(GError) error = nullptr;
    // Keep GIO's shared bus alive until any queued activation reaches the bus. Exiting
    // immediately after a synchronous launch can otherwise lose a D-Bus Open request.
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!open(G_APP_INFO(app), std::vector<std::string>(uris.begin(), uris.end()), context, &error)) {
      kLog.warn("GIO launch failed: {}", error->message);
      return 1;
    }
    if (bus && !g_dbus_connection_flush_sync(bus, nullptr, &error)) {
      // The app may already have launched by other means, so don't trigger a second launch.
      kLog.warn("Could not flush GIO activation: {}", error->message);
    }
    return 0;
  }
} // namespace process::gio
