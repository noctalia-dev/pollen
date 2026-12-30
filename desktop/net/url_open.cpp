#include "net/url_open.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "icons/app_identity.h"
#include "system/process/gio_launch.h"
#include "util/string_utils.h"

#include <algorithm>
#include <gio/gio.h>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace {
  constexpr Logger kLog("url-open");
  constexpr int kFileManagerTimeoutMs = 5000;

  // Blocking; callers run it on a detached thread.
  void launchDefaultForUri(
      const std::string& uri, const std::string& activationToken, std::function<void()> onFailure = {}
  ) {
    GError* error = nullptr;
    if (!process::gio::launch(nullptr, {&uri, 1}, activationToken, &error)) {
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
    g_autoptr(GError) error = nullptr;
    if (process::gio::launch(app, uris, activationToken, &error)) {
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
