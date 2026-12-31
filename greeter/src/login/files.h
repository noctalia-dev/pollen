#pragma once

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <glib/gstdio.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace greeter {
  inline constexpr auto sharedDirectory = "/var/lib/pollen-login-appearance";

  namespace files {
    inline constexpr auto configPath = "/etc/pollen-greeter/config.toml";
    inline constexpr std::size_t maxId = 255;
    inline constexpr int kOpenFlags = O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC;

    inline std::filesystem::path historyPath(const std::filesystem::path& root) {
      if (!root.is_absolute() || std::ranges::contains(root, std::filesystem::path(".."))) {
        return {};
      }
      auto path = root.lexically_normal();
      if (!path.has_filename()) {
        path = path.parent_path();
      }
      if (path == path.root_path() || path == sharedDirectory) {
        return {};
      }
      return path;
    }

    inline bool trusted(const struct stat& status, uid_t owner, mode_t mode) {
      return status.st_uid == owner
          && (mode ? (status.st_mode & 07777) == mode : !(status.st_mode & (S_IWGRP | S_IWOTH)));
    }

    inline int
    openDirectory(int parent, const char* name, uid_t owner, mode_t mode = 0, std::optional<gid_t> group = {}) {
      const int fd = ::openat(parent, name, kOpenFlags | O_DIRECTORY);
      struct stat status{};
      if (fd < 0) {
        return -1;
      }
      if (::fstat(fd, &status) != 0 || !trusted(status, owner, mode) || (group && status.st_gid != *group)) {
        ::close(fd);
        // Only a missing directory can select the package defaults.
        errno = EPERM;
        return -1;
      }
      return fd;
    }

    enum class File { Config, History };

    // Only missing or malformed contents may be replaced. Never replace an unsafe or unreadable file (login_test).
    inline std::optional<std::string> readFile(int directory, const char* name, uid_t owner, File file) {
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
      if (file == File::Config && size > 64 * 1024) {
        return std::nullopt;
      }
      if (file == File::History && size > maxId) {
        return std::string{};
      }
      std::string contents(size, '\0');
      if (::read(fd, contents.data(), size) != status.st_size) {
        return std::nullopt;
      }
      return contents;
    }

    inline constexpr auto lockOutputFile = "lock-output";

    inline bool validText(std::string_view text) {
      return text.size() <= 256 && std::ranges::none_of(text, [](unsigned char ch) { return ch < 32 || ch == 127; });
    }

    inline std::string readLockOutput(const std::filesystem::path& directory, uid_t owner) {
      g_autofd int fd = openDirectory(AT_FDCWD, directory.c_str(), owner);
      if (fd < 0) {
        return {};
      }
      const auto output = readFile(fd, lockOutputFile, owner, File::Config);
      return output && validText(*output) ? *output : std::string{};
    }
  } // namespace files
} // namespace greeter
