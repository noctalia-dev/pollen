#include "net/url_open.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "icons/app_identity.h"
#include "theme/qt_environment.h"
#include "util/string_utils.h"

#include <algorithm>
#include <gio/gio.h>
#include <optional>
#include <ranges>
#include <thread>
#include <utility>
#include <vector>

namespace {
  constexpr Logger kLog("url-open");
  constexpr int kFileManagerTimeoutMs = 5000;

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

  // Blocking; callers run it on a detached thread.
  void launchDefaultForUri(
      const std::string& uri, const std::string& activationToken, std::function<void()> onFailure = {}
  ) {
    g_autoptr(GAppLaunchContext) launchContext = createLaunchContext(activationToken);
    // GIO passes the context token to portal and D-Bus launches as well as child processes.
    GError* error = nullptr;
    if (!g_app_info_launch_default_for_uri(uri.c_str(), launchContext, &error)) {
      if (onFailure) {
        DeferredCall::callLater(std::move(onFailure));
      } else {
        kLog.warn("default handler launch failed: {}", error != nullptr ? error->message : "unknown error");
      }
    }
    g_clear_error(&error);
  }

  // Blocking; callers run it on a detached thread.
  bool callFileManager(const char* method, const std::vector<std::string>& uris, const std::string& activationToken) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
      kLog.debug("session bus unavailable: {}", error != nullptr ? error->message : "unknown error");
      g_clear_error(&error);
      return false;
    }

    GVariantBuilder items;
    g_variant_builder_init(&items, G_VARIANT_TYPE_STRING_ARRAY);
    for (const auto& uri : uris) {
      g_variant_builder_add(&items, "s", uri.c_str());
    }
    // Default flags let D-Bus activate a file manager that is not running yet.
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", method,
        g_variant_new("(ass)", &items, activationToken.c_str()), nullptr, G_DBUS_CALL_FLAGS_NONE, kFileManagerTimeoutMs,
        nullptr, &error
    );
    const bool ok = reply != nullptr;
    if (!ok) {
      kLog.debug("FileManager1.{} failed: {}", method, error != nullptr ? error->message : "unknown error");
    }
    if (reply != nullptr) {
      g_variant_unref(reply);
    }
    g_clear_error(&error);
    g_object_unref(bus);
    return ok;
  }

  bool openFolders(std::vector<std::string> uris, const std::string& activationToken) {
    // Editors can advertise inode/directory for opening projects. FileManager1 may also belong to a
    // different manager than the one the user picked in Default Apps.
    g_autoptr(GAppInfo) app = g_app_info_get_default_for_type("inode/directory", false);
    const char* id = app ? g_app_info_get_id(app) : nullptr;
    const auto entry = id ? app_identity::findDesktopEntryExact(id, *desktopEntriesSnapshot()) : std::nullopt;
    const auto categories = StringUtils::split(entry ? std::string_view(entry->categories) : std::string_view{}, ';');
    const bool manager = std::ranges::contains(categories, "FileManager");
    if (!manager && callFileManager("ShowFolders", uris, activationToken)) {
      return true;
    }
    if (!app
        || (!manager
            && (std::ranges::contains(categories, "TextEditor") || std::ranges::contains(categories, "IDE")))) {
      return false;
    }
    g_autoptr(GAppLaunchContext) context = createLaunchContext(activationToken);
    g_autoptr(GError) error = nullptr;
    g_autoptr(GList) locations = nullptr;
    for (auto& uri : std::views::reverse(uris)) {
      locations = g_list_prepend(locations, uri.data());
    }
    if (g_app_info_launch_uris(app, locations, context, &error)) {
      return true;
    }
    kLog.warn("folder launch failed: {}", error->message);
    return manager && callFileManager("ShowFolders", uris, activationToken);
  }
} // namespace

namespace net {

  std::optional<std::string> fileUri(const std::filesystem::path& path) {
    if (path.empty() || !path.is_absolute()) {
      return std::nullopt;
    }
    GError* error = nullptr;
    char* uri = g_filename_to_uri(path.c_str(), nullptr, &error);
    if (uri == nullptr) {
      kLog.warn("cannot build a file URI: {}", error != nullptr ? error->message : "unknown error");
      g_clear_error(&error);
      return std::nullopt;
    }
    std::string out(uri);
    g_free(uri);
    return out;
  }

  bool openInBrowser(const std::string& url, const std::string& activationToken, std::function<void()> onFailure) {
    if (url.empty()) {
      return false;
    }

    std::thread([url, activationToken, onFailure = std::move(onFailure)] mutable {
      launchDefaultForUri(url, activationToken, std::move(onFailure));
    }).detach();
    return true;
  }

  bool
  openFile(const std::filesystem::path& path, const std::string& activationToken, std::function<void()> onFailure) {
    auto uri = fileUri(path);
    if (!uri.has_value()) {
      return false;
    }

    std::thread([uri = std::move(*uri), activationToken, onFailure = std::move(onFailure)] mutable {
      launchDefaultForUri(uri, activationToken, std::move(onFailure));
    }).detach();
    return true;
  }

  bool revealFile(const std::filesystem::path& path, const std::string& activationToken) {
    return fileManager(FileManagerAction::Reveal, std::span(&path, 1), activationToken, {});
  }

  bool fileManager(
      FileManagerAction action, std::span<const std::filesystem::path> paths, const std::string& activationToken,
      std::function<void()> onFailure
  ) {
    if (paths.empty()) {
      return false;
    }
    std::vector<std::string> uris;
    uris.reserve(paths.size());
    for (const auto& path : paths) {
      auto uri = fileUri(path);
      if (!uri) {
        return false;
      }
      uris.push_back(std::move(*uri));
    }
    auto parent = action == FileManagerAction::Reveal ? fileUri(paths.front().parent_path()) : std::nullopt;
    std::thread([action, uris = std::move(uris), parent = std::move(parent), activationToken,
                 onFailure = std::move(onFailure)] mutable {
      const bool opened = action == FileManagerAction::OpenFolders
          ? openFolders(std::move(uris), activationToken)
          : callFileManager(
                action == FileManagerAction::Properties ? "ShowItemProperties" : "ShowItems", uris, activationToken
            );
      if (opened) {
        return;
      }
      if (parent && openFolders({*parent}, activationToken)) {
        return;
      }
      if (onFailure) {
        DeferredCall::callLater(std::move(onFailure));
      }
    }).detach();
    return true;
  }
} // namespace net
