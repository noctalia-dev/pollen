#include "login/sessions.h"

#include "login/discovery.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <glib.h>
#include <optional>
#include <pwd.h>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <utility>

namespace greeter {
  namespace {
    namespace fs = std::filesystem;
    constexpr auto kGroup = G_KEY_FILE_DESKTOP_GROUP;

    bool trusted(const fs::path& path, uid_t owner, mode_t type) {
      struct stat status{};
      return ::stat(path.c_str(), &status) == 0
          && (status.st_mode & S_IFMT) == type
          && status.st_uid == owner
          && !(status.st_mode & (S_IWGRP | S_IWOTH));
    }

    // GLib also accepts shell syntax. Desktop entry arguments instead use whole-argument double quotes.
    bool validQuoting(std::string_view exec) {
      bool quoted = false;
      for (std::size_t i = 0; i < exec.size(); ++i) {
        const char ch = exec[i];
        if (ch == '"') {
          if (quoted ? i + 1 < exec.size() && exec[i + 1] != ' ' : i > 0 && exec[i - 1] != ' ') {
            return false;
          }
          quoted = !quoted;
        } else if (!quoted) {
          if (std::string_view("\t\n\r'\\><~|&;$*?#()`").contains(ch)) {
            return false;
          }
        } else if (ch == '\\') {
          if (++i == exec.size() || !std::string_view("\"`$\\").contains(exec[i])) {
            return false;
          }
        } else if (ch == '%') {
          if (++i == exec.size() || exec[i] != '%') {
            return false;
          }
        } else if (ch == '`' || ch == '$') {
          return false;
        }
      }
      return !quoted;
    }

    bool parseExec(GKeyFile* key, const fs::path& path, Session& session) {
      g_autoptr(GError) error = nullptr;
      g_autofree char* exec = g_key_file_get_string(key, kGroup, "Exec", &error);
      g_auto(GStrv) args = nullptr;
      if (error || !validQuoting(exec) || !g_shell_parse_argv(exec, nullptr, &args, nullptr)) {
        return false;
      }
      bool fileCode = false;
      for (auto** arg = args; *arg; ++arg) {
        const std::string_view token(*arg);
        if (arg != args && token == "%i") {
          if (!session.icon.empty()) {
            session.cmd.emplace_back("--icon");
            session.cmd.push_back(session.icon);
          }
          continue;
        }
        std::string value;
        for (std::size_t i = 0; i < token.size(); ++i) {
          if (token[i] != '%') {
            value += token[i];
            continue;
          }
          if (++i == token.size() || (arg == args && token[i] != '%')) {
            return false;
          }
          switch (token[i]) {
          case '%':
            value += '%';
            break;
          case 'c':
            value += session.name;
            break;
          case 'k':
            value += path.native();
            break;
          case 'F':
          case 'U':
            if (token.size() != 2) {
              return false;
            }
            [[fallthrough]];
          case 'u':
          case 'f':
            // No files are opened when starting a session.
            if (std::exchange(fileCode, true)) {
              return false;
            }
            break;
          default:
            return false;
          }
        }
        if (!value.empty() || token.empty()) {
          session.cmd.push_back(std::move(value));
        }
      }
      return !session.cmd.empty() && !session.cmd.front().contains('=') && discovery::executable(session.cmd.front());
    }

    std::optional<Session> readEntry(const fs::path& path, const std::string& id) {
      g_autoptr(GKeyFile) key = g_key_file_new();
      if (!g_key_file_load_from_file(key, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
        return std::nullopt;
      }
      for (const auto* flag : {"Hidden", "NoDisplay", "Terminal"}) {
        g_autoptr(GError) error = nullptr;
        if (g_key_file_has_key(key, kGroup, flag, nullptr)
            && (g_key_file_get_boolean(key, kGroup, flag, &error) || error)) {
          return std::nullopt;
        }
      }
      g_autofree char* type = g_key_file_get_string(key, kGroup, "Type", nullptr);
      g_autofree char* name = g_key_file_get_locale_string(key, kGroup, "Name", nullptr, nullptr);
      if ((type && std::string_view(type) != "Application") || !name || StringUtils::trimView(name).empty()) {
        return std::nullopt;
      }
      if (g_key_file_has_key(key, kGroup, "TryExec", nullptr)) {
        g_autofree char* test = g_key_file_get_string(key, kGroup, "TryExec", nullptr);
        if (!test || !discovery::executable(test)) {
          return std::nullopt;
        }
      }
      g_autofree char* icon = g_key_file_get_locale_string(key, kGroup, "Icon", nullptr, nullptr);
      Session session{.id = id, .name = name, .icon = icon ? icon : ""};
      if (!parseExec(key, path, session)) {
        return std::nullopt;
      }
      session.env = {"XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=" + id};
      g_auto(GStrv) names = g_key_file_get_string_list(key, kGroup, "DesktopNames", nullptr, nullptr);
      std::string current;
      if (names) {
        for (auto** item = names; *item; ++item) {
          if (const auto part = StringUtils::trimView(*item); !part.empty()) {
            if (!current.empty()) {
              current += ':';
            }
            current += part;
          }
        }
      }
      if (!current.empty()) {
        session.env.push_back("XDG_CURRENT_DESKTOP=" + current);
      }
      return session;
    }
  } // namespace

  std::optional<fs::path> discovery::executable(const fs::path& program) {
    const auto usable = [](const fs::path& path) {
      return g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR) && ::access(path.c_str(), X_OK) == 0;
    };
    if (program.is_absolute()) {
      return usable(program) ? std::optional{program} : std::nullopt;
    }
    if (program.empty() || program.has_parent_path()) {
      return {};
    }
    constexpr std::array dirs{"/usr/local/bin", "/usr/bin", "/bin", "/run/current-system/sw/bin"};
    for (const auto* dir : dirs) {
      if (usable(dir / program)) {
        return dir / program;
      }
    }
    return {};
  }

  std::vector<Session> discovery::scan(std::span<const fs::path> directories, uid_t owner) {
    std::vector<Session> result;
    std::unordered_set<std::string> seen;
    for (const auto& dir : directories) {
      if (!trusted(dir, owner, S_IFDIR)) {
        continue;
      }
      std::error_code ec;
      for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator{}; it.increment(ec)) {
        const auto& path = it->path();
        if (path.extension() != ".desktop" || !trusted(path, owner, S_IFREG)) {
          continue;
        }
        // A hidden entry masks the same desktop id in lower priority directories (login_test).
        const auto id = path.stem().string();
        if (!g_utf8_validate(id.c_str(), -1, nullptr) || !seen.insert(id).second) {
          continue;
        }
        if (auto session = readEntry(path, id)) {
          result.push_back(std::move(*session));
        }
      }
    }
    std::ranges::sort(result, [](const Session& a, const Session& b) {
      const int order = g_utf8_collate(a.name.c_str(), b.name.c_str());
      return order == 0 ? a.id < b.id : order < 0;
    });
    return result;
  }

  std::vector<Session> sessions() {
    const fs::path dirs[]{
        "/usr/local/share/wayland-sessions", "/usr/share/wayland-sessions",
        "/run/current-system/sw/share/wayland-sessions"
    };
    return discovery::scan(dirs, 0);
  }

  std::vector<Account> discovery::accounts(std::FILE* passwd, uid_t greeter) {
    constexpr std::string_view excluded[]{"root", "nobody", "greeter", "greetd", "sddm", "gdm", "lightdm"};
    std::vector<Account> result;
    while (const auto* entry = ::fgetpwent(passwd)) {
      const std::string_view name(entry->pw_name);
      const auto shell = StringUtils::pathTail(entry->pw_shell);
      if (entry->pw_uid < 1000
          || entry->pw_uid > 60000
          || entry->pw_uid == greeter
          || name.empty()
          || std::ranges::contains(excluded, name)
          || shell == "false"
          || shell == "nologin"
          || !g_utf8_validate(entry->pw_name, -1, nullptr)) {
        continue;
      }
      result.push_back({entry->pw_name, entry->pw_uid});
    }
    // Keep the first local passwd record for a duplicate name (login_test).
    std::ranges::stable_sort(result, {}, &Account::name);
    result.erase(std::ranges::unique(result, {}, &Account::name).begin(), result.end());
    return result;
  }

  std::string publicAvatar(const std::string& name) {
    // Login may use the public AccountsService copy, never a path inside another user's home.
    if (name.empty() || name == "." || name == ".." || name.contains('/') || name.contains('\0')) {
      return {};
    }
    const auto path = "/var/lib/AccountsService/icons/" + name;
    struct stat status{};
    if (::lstat(path.c_str(), &status) != 0 || !S_ISREG(status.st_mode) || ::access(path.c_str(), R_OK) != 0) {
      return {};
    }
    return path;
  }

  std::vector<Account> users() {
    // Reading the local file avoids NSS enumeration of network accounts. They can still log in by name.
    auto* passwd = std::fopen("/etc/passwd", "re");
    if (!passwd) {
      return {};
    }
    auto result = discovery::accounts(passwd, ::getuid());
    std::fclose(passwd);
    for (auto& account : result) {
      account.avatar = publicAvatar(account.name);
    }
    return result;
  }
} // namespace greeter
