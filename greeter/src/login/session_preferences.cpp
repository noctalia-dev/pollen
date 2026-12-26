#include "login/session_preferences.h"

#include "auth/session_user.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <format>
#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#include <toml++/toml.hpp>
#pragma GCC diagnostic pop

namespace greeter {
  namespace {
    namespace fs = std::filesystem;
    constexpr int kOpenFlags = O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC;
    constexpr std::size_t kMaxId = 255;

    bool validId(std::string_view id) {
      return !id.empty()
          && id.size() <= kMaxId
          && g_utf8_validate(id.data(), static_cast<gssize>(id.size()), nullptr)
          && std::ranges::none_of(id, [](unsigned char ch) { return ch < ' ' || ch == '/' || ch == 0x7f; });
    }

    bool trusted(const struct stat& status, uid_t owner, mode_t mode) {
      return status.st_uid == owner
          && (mode ? (status.st_mode & 07777) == mode : !(status.st_mode & (S_IWGRP | S_IWOTH)));
    }

    int openDirectory(int parent, const char* name, uid_t owner, mode_t mode = 0) {
      g_autofd int fd = ::openat(parent, name, kOpenFlags | O_DIRECTORY);
      struct stat status{};
      if (fd < 0 || ::fstat(fd, &status) != 0 || !trusted(status, owner, mode)) {
        return -1;
      }
      return std::exchange(fd, -1);
    }

    enum class File { Config, History };

    // Only missing or malformed contents may be replaced. Never replace an unsafe or unreadable file (login_test).
    std::optional<std::string> readFile(int directory, const char* name, uid_t owner, File file) {
      g_autofd int fd = ::openat(directory, name, kOpenFlags);
      if (fd < 0) {
        if (errno == ENOENT) {
          return std::string{};
        }
        return std::nullopt;
      }
      struct stat status{};
      if (::fstat(fd, &status) != 0
          || !S_ISREG(status.st_mode)
          || !trusted(status, owner, file == File::History ? 0600 : 0)) {
        return std::nullopt;
      }
      const auto size = static_cast<std::size_t>(status.st_size);
      if (size > (file == File::History ? kMaxId : 64 * 1024)) {
        return std::string{};
      }
      std::string contents(size, '\0');
      if (::read(fd, contents.data(), size) != status.st_size) {
        return std::nullopt;
      }
      return contents;
    }

    int historyDirectory(const fs::path& home, bool create) {
      if (home.empty()) {
        return -1;
      }
      const auto uid = ::getuid();
      g_autofd int directory = openDirectory(AT_FDCWD, home.c_str(), uid);
      constexpr std::pair<const char*, mode_t> parts[]{{".local", 0}, {"state", 0}, {"pollen-greeter", 0700}};
      for (const auto& [part, mode] : parts) {
        if (directory < 0 || (create && ::mkdirat(directory, part, 0700) != 0 && errno != EEXIST)) {
          return -1;
        }
        const int next = openDirectory(directory, part, uid, mode);
        ::close(directory);
        directory = next;
      }
      return std::exchange(directory, -1);
    }

    std::string historyName(uid_t account) { return std::format("{}.session", account); }
  } // namespace

  SessionPreferences SessionPreferences::load() {
    return load(
        "/etc/pollen-greeter/config.toml", 0, ::getuid() == 0 ? std::string{} : sessionUser(nullptr, UserField::Home)
    );
  }

  SessionPreferences SessionPreferences::load(const fs::path& config, uid_t configOwner, const fs::path& home) {
    SessionPreferences result;
    if (home.is_absolute() && !std::ranges::contains(home, fs::path(".."))) {
      auto path = home.lexically_normal();
      if (!path.has_filename()) {
        path = path.parent_path();
      }
      if (path != path.root_path()) {
        result.m_home = std::move(path);
      }
    }
    g_autofd int directory = openDirectory(AT_FDCWD, config.parent_path().c_str(), configOwner);
    if (directory < 0) {
      return result;
    }
    const auto contents = readFile(directory, config.filename().c_str(), configOwner, File::Config);
    if (!contents || contents->empty()) {
      return result;
    }
    try {
      const auto table = toml::parse(*contents);
      if (const auto id = table["session"]["default"].value<std::string_view>(); id && validId(*id)) {
        result.m_default = *id;
      }
    } catch (const toml::parse_error&) {
      // An invalid administrator preference must not prevent login.
    }
    return result;
  }

  std::size_t SessionPreferences::select(std::span<const Session> available, std::optional<uid_t> account) const {
    if (available.empty()) {
      return 0;
    }
    std::string remembered;
    if (account) {
      g_autofd int directory = historyDirectory(m_home, false);
      if (directory >= 0) {
        auto id = readFile(directory, historyName(*account).c_str(), ::getuid(), File::History);
        if (id && validId(*id)) {
          remembered = std::move(*id);
        }
      }
    }
    const std::string_view ids[]{remembered, m_default, "pollen", "umbriel"};
    for (const auto id : ids) {
      if (!id.empty()) {
        const auto it = std::ranges::find(available, id, &Session::id);
        if (it != available.end()) {
          return static_cast<std::size_t>(it - available.begin());
        }
      }
    }
    return 0;
  }

  bool SessionPreferences::remember(uid_t account, std::string_view id) const {
    if (!validId(id)) {
      return false;
    }
    g_autofd int directory = historyDirectory(m_home, true);
    if (directory < 0) {
      return false;
    }
    const auto name = historyName(account);
    const auto current = readFile(directory, name.c_str(), ::getuid(), File::History);
    if (!current || *current == id) {
      return current.has_value();
    }
    // Keep GLib's atomic replacement relative to the directory we checked, even if an ancestor moves.
    const auto path = std::format("/proc/self/fd/{}/{}", directory, name);
    constexpr auto flags =
        static_cast<GFileSetContentsFlags>(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE);
    return g_file_set_contents_full(path.c_str(), id.data(), static_cast<gssize>(id.size()), flags, 0600, nullptr);
  }
} // namespace greeter
