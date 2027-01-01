#include "ipc/authorization.h"
#include "login/shared.h"
#include "pollen-desktop-ipc/login.h"

#include <format>
#include <glib/gstdio.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
  using namespace pollen::login;
  using greeter::Shared;
  constexpr auto authority = "org.freedesktop.PolicyKit1";
  constexpr auto busName = "org.freedesktop.DBus";

  bool automaticUpdate(std::string_view method) {
    return method == update || method == updateDisplays || method == updatePointer || method == updateLockOutput;
  }

  std::optional<uid_t> caller(GDBusConnection* bus, const char* sender) {
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(
        bus, busName, "/org/freedesktop/DBus", busName, "GetConnectionUnixUser", g_variant_new("(s)", sender),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr
    );
    if (!result) {
      return {};
    }
    guint32 uid;
    g_variant_get(result, "(u)", &uid);
    if (uid == 0 || uid == G_MAXUINT32) {
      return {};
    }
    return uid;
  }

  struct Verdict {
    bool allowed = false;
    bool challenge = false;
  };

  Verdict
  check(GDBusConnection* bus, const char* sender, std::string_view method, const std::string& account, bool interact) {
    GVariantBuilder subject;
    g_variant_builder_init(&subject, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&subject, "{sv}", "name", g_variant_new_string(sender));
    // Authenticate the original system-bus peer, never a PID or user supplied in the snapshot.
    const bool automatic = automaticUpdate(method);
    const auto* action = automatic ? "dev.noctalia.pollen.greeter.update"
        : method == disable        ? "dev.noctalia.pollen.greeter.disable"
                                   : "dev.noctalia.pollen.greeter.configure";
    GVariantBuilder details;
    g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));
    g_variant_builder_add(&details, "{ss}", "account", account.c_str());
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
        bus, authority, "/org/freedesktop/PolicyKit1/Authority", "org.freedesktop.PolicyKit1.Authority",
        "CheckAuthorization",
        g_variant_new("((sa{sv})sa{ss}us)", "system-bus-name", &subject, action, &details, interact ? 1U : 0U, ""),
        G_VARIANT_TYPE("((bba{ss}))"), G_DBUS_CALL_FLAGS_NONE,
        static_cast<int>(pollen::ipc::authorizationTimeout.count()), nullptr, nullptr
    );
    if (!reply) {
      return {};
    }
    gboolean allowed = FALSE;
    gboolean challenge = FALSE;
    g_variant_get(reply, "((bb@a{ss}))", &allowed, &challenge, nullptr);
    return {allowed != FALSE, challenge != FALSE};
  }

  bool authorized(GDBusConnection* bus, const char* sender, std::string_view method, const std::string& account) {
    return check(bus, sender, method, account, !automaticUpdate(method)).allowed;
  }

  GBytes* incoming(GDBusMethodInvocation* invocation, GVariant* args) {
    auto* fds = g_dbus_message_get_unix_fd_list(g_dbus_method_invocation_get_message(invocation));
    int index;
    g_variant_get(args, "(h)", &index);
    if (index != 0 || !fds || g_unix_fd_list_get_length(fds) != 1) {
      return nullptr;
    }
    g_autofd int fd = g_unix_fd_list_get(fds, 0, nullptr);
    struct stat s{};
    const int flags = fcntl(fd, F_GET_SEALS);
    if (flags < 0
        || (flags & seals) != seals
        || fstat(fd, &s) != 0
        || !S_ISREG(s.st_mode)
        || s.st_size < 1
        || static_cast<std::size_t>(s.st_size) > maxBytes) {
      return nullptr;
    }
    g_autoptr(GMappedFile) mapping = g_mapped_file_new_from_fd(fd, FALSE, nullptr);
    return mapping ? g_mapped_file_get_bytes(mapping) : nullptr;
  }

  State handle(
      GDBusConnection* bus, const char* sender, std::string_view method, GVariant* args,
      GDBusMethodInvocation* invocation
  ) {
    const auto uid = caller(bus, sender);
    if (!uid) {
      return State::Denied;
    }
    const auto* user = getpwuid(*uid);
    if (!user || !user->pw_name) {
      return State::Denied;
    }
    const std::string name = user->pw_name;
    const auto current = Shared::read(greeter::sharedDirectory, 0);
    const bool mine = current && current->uid == *uid && current->account == name;
    if (method == status) {
      return !current ? State::Off : mine ? State::Mine : State::Other;
    }
    const bool automatic = automaticUpdate(method);
    if (automatic && !mine) {
      return State::Denied;
    }
    if (!automatic && method != enable && method != disable) {
      return State::Denied;
    }
    // Enable is open to any bus peer. Turn away those polkit would refuse before
    // parsing their payload as root.
    if (method == enable) {
      const auto verdict = check(bus, sender, method, name, false);
      if (!verdict.allowed && !verdict.challenge) {
        return State::Denied;
      }
    }
    g_autoptr(GBytes) bytes = nullptr;
    if (method == enable || method == update) {
      bytes = incoming(invocation, args);
      const auto next = Shared::parse(bytes);
      if (!next || next->uid != *uid || next->account != name) {
        return State::Failed;
      }
    }
    // The operator may have switched sessions or closed Settings during the prompt.
    if (!authorized(bus, sender, method, name)
        || (!automatic && !authorized(bus, sender, update, name))
        || caller(bus, sender) != uid) {
      return State::Denied;
    }
    if (method == updateLockOutput) {
      const char* output;
      g_variant_get(args, "(&s)", &output);
      return Shared::writeLockOutput(greeter::sharedDirectory, 0, output) ? State::Mine : State::Failed;
    }
    if (method == updatePointer) {
      g_autoptr(GVariant) pointer = g_variant_get_child_value(args, 0);
      return Shared::writePointer(greeter::sharedDirectory, 0, pointer) ? State::Mine : State::Failed;
    }
    if (method == updateDisplays) {
      g_autoptr(GVariant) displays = g_variant_get_child_value(args, 0);
      return Shared::writeDisplays(greeter::sharedDirectory, 0, displays) ? State::Mine : State::Failed;
    }
    if (!Shared::replace(greeter::sharedDirectory, 0, bytes, method == enable)) {
      return State::Failed;
    }
    return method == disable ? State::Off : State::Mine;
  }

  struct Service {
    GMainLoop* loop;
    guint idle = 0;
    void wait() {
      if (idle) {
        g_source_remove(idle);
      }
      idle = g_timeout_add_seconds(
          15,
          [](gpointer data) -> gboolean {
            g_main_loop_quit(static_cast<GMainLoop*>(data));
            return G_SOURCE_REMOVE;
          },
          loop
      );
    }
  };

  void call(
      GDBusConnection* bus, const char* sender, const char*, const char*, const char* method, GVariant* args,
      GDBusMethodInvocation* invocation, gpointer data
  ) {
    const auto result = handle(bus, sender, method, args, invocation);
    g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", static_cast<guint32>(result)));
    static_cast<Service*>(data)->wait();
  }
} // namespace

int main() {
  using namespace pollen::login;
  if (getuid() != 0 || geteuid() != 0) {
    return 1;
  }
  umask(0022);
  const auto xml = std::format(
      "<node><interface name='{}'>"
      "<method name='{}'><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='h' direction='in'/><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='h' direction='in'/><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='{}' direction='in'/><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='{}' direction='in'/><arg type='u' direction='out'/></method>"
      "<method name='{}'><arg type='s' direction='in'/><arg type='u' direction='out'/></method>"
      "</interface></node>",
      service, status, enable, disable, update, updateDisplays, displaySignature, updatePointer, pointerSignature,
      updateLockOutput
  );
  g_autoptr(GDBusNodeInfo) api = g_dbus_node_info_new_for_xml(xml.c_str(), nullptr);
  g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  g_autoptr(GMainLoop) loop = g_main_loop_new(nullptr, FALSE);
  Service app{loop};
  const GDBusInterfaceVTable table{.method_call = call};
  if (!bus
      || !api
      || !g_dbus_connection_register_object(bus, object, api->interfaces[0], &table, &app, nullptr, nullptr)) {
    return 1;
  }
  const auto id = g_bus_own_name_on_connection(
      bus, service, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE, nullptr,
      [](GDBusConnection*, const char*, gpointer data) { g_main_loop_quit(static_cast<GMainLoop*>(data)); }, loop,
      nullptr
  );
  app.wait();
  g_main_loop_run(loop);
  g_bus_unown_name(id);
}
