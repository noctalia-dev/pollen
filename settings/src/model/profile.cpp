#include "model/profile.h"

#include <gio/gio.h>
#include <string_view>
#include <unistd.h>

namespace pollen {
  namespace {
    bool readableImage(const std::string& path) {
      return g_path_is_absolute(path.c_str())
          && g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)
          && access(path.c_str(), R_OK) == 0;
    }

    void readAccountsService(Profile& profile) {
      g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
      if (!bus) {
        return;
      }
      constexpr auto service = "org.freedesktop.Accounts";
      const auto uid = static_cast<gint64>(getuid());
      g_autoptr(GVariant) user = g_dbus_connection_call_sync(
          bus, service, "/org/freedesktop/Accounts", service, "FindUserById", g_variant_new("(x)", uid),
          G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 350, nullptr, nullptr
      );
      if (!user) {
        return;
      }
      const char* path = nullptr;
      g_variant_get(user, "(&o)", &path);
      g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
          bus, service, path, "org.freedesktop.DBus.Properties", "GetAll",
          g_variant_new("(s)", "org.freedesktop.Accounts.User"), G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 350,
          nullptr, nullptr
      );
      if (!reply) {
        return;
      }
      g_autoptr(GVariant) properties = g_variant_get_child_value(reply, 0);
      guint64 owner = 0;
      if (!g_variant_lookup(properties, "Uid", "t", &owner) || owner != static_cast<guint64>(uid)) {
        return;
      }
      const char* name = nullptr;
      const char* picture = nullptr;
      if (g_variant_lookup(properties, "RealName", "&s", &name) && *name) {
        profile.displayName = name;
      }
      if (g_variant_lookup(properties, "IconFile", "&s", &picture) && readableImage(picture)) {
        profile.picture = picture;
      }
    }
  } // namespace

  Profile readProfile() {
    Profile profile;
    const auto* name = g_get_real_name();
    if (name && *name && std::string_view(name) != "Unknown" && g_utf8_validate(name, -1, nullptr)) {
      profile.displayName = name;
    } else {
      profile.displayName = g_get_user_name();
    }
    readAccountsService(profile);
    if (profile.picture.empty()) {
      for (const auto* file : {"/.face", "/.face.icon"}) {
        const auto candidate = std::string(g_get_home_dir()) + file;
        if (readableImage(candidate)) {
          profile.picture = candidate;
          break;
        }
      }
    }
    return profile;
  }
} // namespace pollen
