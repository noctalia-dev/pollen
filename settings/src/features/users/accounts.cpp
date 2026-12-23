#include "features/users/accounts.h"

#include "ipc/accounts.h"
#include "render/codecs/image_encoder.h"
#include "render/core/image_decoder.h"
#include "util/string_utils.h"

#include <algorithm>
#include <crypt.h>
#include <cstring>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <ranges>
#include <type_traits>
#include <unistd.h>

namespace pollen::users {
  namespace {
    using namespace accounts;

    struct Service {
      GDBusConnection* bus;
      GCancellable* cancel;
      int timeout = 3000;

      GVariant* properties(const char* object) const {
        g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
            bus, service, object, "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", userInterface),
            G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, timeout, cancel, nullptr
        );
        return reply ? g_variant_get_child_value(reply, 0) : nullptr;
      }

      std::string currentPath() const {
        g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
            bus, service, path, service, findUser, g_variant_new("(x)", static_cast<gint64>(getuid())),
            G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, timeout, cancel, nullptr
        );
        const char* object = "";
        if (reply) {
          g_variant_get(reply, "(&o)", &object);
        }
        return object;
      }

      std::expected<void, Error>
      write(const char* object, const char* method, GVariant* args, std::string* created = nullptr) const {
        g_autoptr(GError) error = nullptr;
        g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
            bus, service, object, std::string_view(object) == path ? service : userInterface, method, args,
            created ? G_VARIANT_TYPE("(o)") : G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
            120000, cancel, &error
        );
        if (!reply) {
          g_autofree char* remote = g_dbus_error_get_remote_error(error);
          if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED)
              || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED)
              || g_strcmp0(remote, "org.freedesktop.Accounts.Error.PermissionDenied") == 0
              || g_strcmp0(remote, "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired") == 0
              || g_strcmp0(remote, "org.freedesktop.PolicyKit1.Error.Cancelled") == 0) {
            return std::unexpected(Error::Denied);
          }
          if (g_strcmp0(remote, "org.freedesktop.Accounts.Error.UserExists") == 0) {
            return std::unexpected(Error::Exists);
          }
          return std::unexpected(Error::Failed);
        }
        if (created) {
          const char* result = nullptr;
          g_variant_get(reply, "(&o)", &result);
          *created = result;
        }
        return {};
      }
    };

    bool readableImage(const std::string& file) {
      return g_path_is_absolute(file.c_str())
          && g_file_test(file.c_str(), G_FILE_TEST_IS_REGULAR)
          && access(file.c_str(), R_OK) == 0;
    }

    std::string faceFile() {
      for (const auto* file : {"/.face", "/.face.icon"}) {
        const auto candidate = std::string(g_get_home_dir()) + file;
        if (readableImage(candidate)) {
          return candidate;
        }
      }
      return {};
    }

    Profile profile(GVariant* props, const char* fallback) {
      const char* name = nullptr;
      const char* picture = nullptr;
      return {
          g_variant_lookup(props, "RealName", "&s", &name) && *name ? name : fallback,
          g_variant_lookup(props, iconFile, "&s", &picture) && readableImage(picture) ? picture : ""
      };
    }

    std::optional<User> localUser(const Service& client, const char* object) {
      g_autoptr(GVariant) props = client.properties(object);
      guint64 id = 0;
      const char* login = nullptr;
      gboolean local = false, system = true, locked = true;
      gint32 type = -1;
      if (!props
          || !g_variant_lookup(props, uid, "t", &id)
          || id == 0
          || id >= G_MAXUINT32
          || !g_variant_lookup(props, "LocalAccount", "b", &local)
          || !local
          || !g_variant_lookup(props, "SystemAccount", "b", &system)
          || system
          || !g_variant_lookup(props, "UserName", "&s", &login)
          || !*login
          || !g_variant_lookup(props, "AccountType", "i", &type)
          || (type != 0 && type != 1)
          || !g_variant_lookup(props, "Locked", "b", &locked)) {
        return std::nullopt;
      }
      User user{id, object, login, profile(props, login), static_cast<Role>(type), locked != 0};
      if (user.current() && user.profile.picture.empty()) {
        user.profile.picture = faceFile();
      }
      return user;
    }

    std::expected<List, Error> readList(const Service& client) {
      g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
          client.bus, service, path, service, "ListCachedUsers", nullptr, G_VARIANT_TYPE("(ao)"),
          G_DBUS_CALL_FLAGS_NONE, client.timeout, client.cancel, nullptr
      );
      if (!reply) {
        return std::unexpected(Error::Unavailable);
      }
      List list;
      auto add = [&](const char* object) {
        if (auto user = localUser(client, object); user && !std::ranges::contains(list, user->id, &User::id)) {
          list.push_back(std::move(*user));
        }
      };
      g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
      GVariantIter iter;
      g_variant_iter_init(&iter, objects);
      const char* object = nullptr;
      while (g_variant_iter_next(&iter, "&o", &object)) {
        if (g_cancellable_is_cancelled(client.cancel)) {
          return std::unexpected(Error::Unavailable);
        }
        add(object);
      }
      if (!std::ranges::any_of(list, &User::current)) {
        if (const auto current = client.currentPath(); !current.empty()) {
          add(current.c_str());
        }
      }
      std::ranges::sort(list, {}, &User::login);
      return list;
    }

    std::expected<void, Error> changePicture(const Service& client, const User& user, const Picture& picture) {
      // AccountsService copies a small local file. Keep the original and its metadata private.
      if (!readableImage(picture.file)) {
        return std::unexpected(Error::Picture);
      }
      const auto image = loadImageFile(picture.file, 384, true);
      if (!image) {
        return std::unexpected(Error::Picture);
      }
      const auto png = encodePng(image->rgba.data(), image->width, image->height);
      if (png.empty()) {
        return std::unexpected(Error::Picture);
      }
      // Service units may have a private /tmp. Use a private subdirectory of the caller's cache.
      const auto* cache = g_get_user_cache_dir();
      if (!g_path_is_absolute(cache)
          || !g_utf8_validate(cache, -1, nullptr)
          || g_mkdir_with_parents(cache, 0700) != 0) {
        return std::unexpected(Error::Picture);
      }
      auto pattern = std::string(cache) + "/pollen-picture-XXXXXX";
      auto* directory = g_mkdtemp(pattern.data());
      if (!directory) {
        return std::unexpected(Error::Picture);
      }
      const auto file = std::string(directory) + "/picture.png";
      const auto saved = g_file_set_contents(
          file.c_str(), reinterpret_cast<const char*>(png.data()), static_cast<gssize>(png.size()), nullptr
      );
      auto result = saved ? client.write(user.path.c_str(), setIcon, g_variant_new("(s)", file.c_str()))
                          : std::expected<void, Error>(std::unexpected(Error::Picture));
      // Best-effort cleanup after the service has copied the PNG.
      g_unlink(file.c_str());
      g_rmdir(directory);
      return result;
    }

    // Consume and wipe the plaintext before waiting for interactive authorization.
    GVariant* passwordArguments(Password password) {
      char salt[CRYPT_GENSALT_OUTPUT_SIZE];
      crypt_data data{};
      GVariant* args = nullptr;
      if (crypt_gensalt_rn(nullptr, 0, nullptr, 0, salt, sizeof(salt))
          && crypt_rn(password.data(), salt, &data, sizeof(data))) {
        args = g_variant_ref_sink(g_variant_new("(ss)", data.output, ""));
      }
      explicit_bzero(&data, sizeof(data));
      return args;
    }

    std::expected<void, Error> createUser(const Service& client, Create& create) {
      // Prepare the password before creating an account (settings-users-service).
      g_autoptr(GVariant) args = passwordArguments(std::move(create.password));
      if (!args) {
        return std::unexpected(Error::Password);
      }
      std::string created;
      auto result = client.write(
          path, "CreateUser",
          g_variant_new("(ssi)", create.login.c_str(), create.name.c_str(), static_cast<int>(create.role)), &created
      );
      if (!result) {
        return result;
      }
      // Never apply a password to an unexpected object or delete a partly created account.
      auto fresh = localUser(client, created.c_str());
      if (!fresh
          || fresh->login != create.login
          || fresh->current()
          || !client.write(created.c_str(), "SetPassword", args)) {
        return std::unexpected(Error::Incomplete);
      }
      return {};
    }
  } // namespace

  Password::Password(std::string_view text) : m_text(text.size() + 1) { std::ranges::copy(text, m_text.begin()); }
  Password::~Password() {
    if (!m_text.empty()) {
      explicit_bzero(m_text.data(), m_text.size());
    }
  }

  bool User::current() const { return id == getuid(); }

  bool protectedAdmin(const List& list, const User& target) {
    return target.role == Role::Administrator && !target.locked && std::ranges::none_of(list, [&](const User& other) {
             return other.id != target.id && other.role == Role::Administrator && !other.locked;
           });
  }

  Profile readProfile() {
    const auto* name = g_get_real_name();
    const auto* fallback = name && *name && std::string_view(name) != "Unknown" && g_utf8_validate(name, -1, nullptr)
        ? name
        : g_get_user_name();
    Profile result{fallback, {}};
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    if (bus) {
      const Service client{bus, nullptr, 350};
      if (const auto object = client.currentPath(); !object.empty()) {
        g_autoptr(GVariant) props = client.properties(object.c_str());
        guint64 owner = 0;
        if (props && g_variant_lookup(props, accounts::uid, "t", &owner) && owner == getuid()) {
          result = profile(props, fallback);
        }
      }
    }
    if (result.picture.empty()) {
      result.picture = faceFile();
    }
    return result;
  }

  std::optional<Error> validate(const Request& request) {
    auto nameValid = [](const std::string& name) {
      return !StringUtils::isBlank(name)
          && name.find_first_of(":,\r\n\0", 0, 5) == std::string::npos
          && g_utf8_validate(name.c_str(), -1, nullptr);
    };
    const Password* password = nullptr;
    if (const auto* create = std::get_if<Create>(&request)) {
      const auto& login = create->login;
      if (login.empty()
          || login.size() > 32
          || (!g_ascii_islower(login.front()) && login.front() != '_')
          || login.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789-") != std::string::npos) {
        return Error::Login;
      }
      if (!nameValid(create->name)) {
        return Error::Name;
      }
      password = &create->password;
    } else {
      const auto& change = std::get<Edit>(request).change;
      if (const auto* rename = std::get_if<Rename>(&change); rename && !nameValid(rename->name)) {
        return Error::Name;
      }
      password = std::get_if<Password>(&change);
    }
    if (password
        && (password->size() == 0
            || password->size() >= CRYPT_MAX_PASSPHRASE_SIZE
            || std::strlen(password->data()) != password->size())) {
      return Error::Password;
    }
    return std::nullopt;
  }

  std::expected<List, Error> listUsers(GCancellable* cancel) {
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel, nullptr);
    if (!bus) {
      return std::unexpected(Error::Unavailable);
    }
    return readList({bus, cancel});
  }

  std::expected<void, Error> apply(Request request, GCancellable* cancel) {
    if (const auto error = validate(request)) {
      return std::unexpected(*error);
    }
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel, nullptr);
    if (!bus) {
      return std::unexpected(Error::Unavailable);
    }
    const Service client{bus, cancel};
    if (auto* create = std::get_if<Create>(&request)) {
      return createUser(client, *create);
    }
    auto& [user, change] = std::get<Edit>(request);
    const auto list = readList(client);
    if (!list) {
      return std::unexpected(list.error());
    }
    if (!std::ranges::contains(*list, user)) {
      return std::unexpected(Error::Changed);
    }
    return std::visit(
        [&](auto& action) -> std::expected<void, Error> {
          using Action = std::decay_t<decltype(action)>;
          if constexpr (std::is_same_v<Action, Rename>) {
            return client.write(user.path.c_str(), "SetRealName", g_variant_new("(s)", action.name.c_str()));
          } else if constexpr (std::is_same_v<Action, Picture>) {
            return changePicture(client, user, action);
          } else if constexpr (std::is_same_v<Action, Password>) {
            g_autoptr(GVariant) args = passwordArguments(std::move(action));
            if (!args) {
              return std::unexpected(Error::Password);
            }
            return client.write(user.path.c_str(), "SetPassword", args);
          } else if constexpr (std::is_same_v<Action, Role>) {
            if (user.role == action) {
              return {};
            }
            if (protectedAdmin(*list, user)) {
              return std::unexpected(Error::Protected);
            }
            return client.write(user.path.c_str(), "SetAccountType", g_variant_new("(i)", static_cast<int>(action)));
          } else if constexpr (std::is_same_v<Action, Remove>) {
            if (user.current() || protectedAdmin(*list, user)) {
              return std::unexpected(Error::Protected);
            }
            // AccountsService's second argument removes the home directory when true (settings-users-service).
            return client.write(
                accounts::path, "DeleteUser", g_variant_new("(xb)", static_cast<gint64>(user.id), FALSE)
            );
          }
        },
        change
    );
  }
} // namespace pollen::users
