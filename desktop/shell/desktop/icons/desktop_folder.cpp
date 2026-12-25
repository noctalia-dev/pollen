#include "shell/desktop/icons/desktop_folder.h"

#include "core/deferred_call.h"
#include "core/log.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <format>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <linux/fs.h>
#include <ranges>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>

namespace {
  constexpr Logger kLog("desktop-folder");
  constexpr auto kWatch =
      IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM | IN_MOVE_SELF | IN_DELETE_SELF | IN_ONLYDIR;

  std::filesystem::path desktopPath() {
    g_reload_user_special_dirs_cache();
    const char* dir = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
    if (!dir || !g_path_is_absolute(dir)) {
      return {};
    }
    // XDG disables a user directory by pointing it at HOME. Never list the entire home directory.
    std::error_code ec;
    auto path = std::filesystem::weakly_canonical(dir, ec);
    if (ec || path == path.root_path() || std::filesystem::equivalent(path, g_get_home_dir(), ec)) {
      return {};
    }
    return path;
  }

  std::expected<std::filesystem::path, int> writableDesktop() {
    auto folder = desktopPath();
    if (folder.empty()) {
      return std::unexpected(ENXIO);
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
      return std::unexpected(ec.value());
    }
    return folder;
  }

  std::expected<std::filesystem::path, int> nativeName(const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.contains('/') || name.contains('\0')) {
      return std::unexpected(EINVAL);
    }
    g_autofree char* native = g_filename_from_utf8(name.c_str(), -1, nullptr, nullptr, nullptr);
    if (!native) {
      return std::unexpected(EILSEQ);
    }
    return std::filesystem::path(native);
  }

  enum class LauncherUse { Display, Launch, Rename, Copy };
  constexpr off_t kMaxLauncherBytes = 256 * 1024;

  bool editableLauncher(const struct stat& status) {
    return S_ISREG(status.st_mode)
        && status.st_nlink == 1
        && status.st_uid == ::geteuid()
        && (status.st_mode & S_IWUSR) != 0;
  }

  bool sameItem(const DesktopFile& file) {
    struct stat status{};
    return ::lstat(file.path.c_str(), &status) == 0 && file.device == status.st_dev && file.inode == status.st_ino;
  }

  bool trustedLauncher(const struct stat& status) {
    return (status.st_uid == ::geteuid() || status.st_uid == 0) && !(status.st_mode & (S_IWGRP | S_IWOTH));
  }

  std::expected<std::string, int> loadLauncher(GKeyFile* entry, const DesktopFile& file, LauncherUse use) {
    // Check permissions on the same file we read. A shortcut may have changed since the folder scan.
    const bool editing = use == LauncherUse::Rename;
    g_autofd int fd = ::open(file.path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | (editing ? O_NOFOLLOW : 0));
    struct stat status{};
    if (fd < 0 || ::fstat(fd, &status) != 0) {
      return std::unexpected(errno);
    }
    if (!S_ISREG(status.st_mode) || status.st_size <= 0 || status.st_size > kMaxLauncherBytes) {
      return std::unexpected(EINVAL);
    }
    if (editing && (!editableLauncher(status) || file.device != status.st_dev || file.inode != status.st_ino)) {
      return std::unexpected(EACCES);
    }
    // Installed launchers need no execute bit. Only a trusted source can become an executable copy.
    if ((use == LauncherUse::Launch || use == LauncherUse::Copy) && !trustedLauncher(status)) {
      return std::unexpected(EACCES);
    }
    if (use == LauncherUse::Launch && ::faccessat(fd, "", X_OK, AT_EMPTY_PATH | AT_EACCESS) != 0) {
      return std::unexpected(errno);
    }
    const auto flags =
        static_cast<GKeyFileFlags>(G_KEY_FILE_KEEP_TRANSLATIONS | (editing ? G_KEY_FILE_KEEP_COMMENTS : 0));
    std::string data(static_cast<std::size_t>(status.st_size), '\0');
    const auto count = ::read(fd, data.data(), data.size());
    if (count != status.st_size) {
      return std::unexpected(count < 0 ? errno : EIO);
    }
    if (data.contains('\0')
        || !g_key_file_load_from_data(entry, data.data(), data.size(), flags, nullptr)
        || !g_key_file_has_group(entry, G_KEY_FILE_DESKTOP_GROUP)) {
      return std::unexpected(EINVAL);
    }
    return data;
  }

  std::optional<DesktopFile::LaunchInfo> readLaunchInfo(GKeyFile* entry) {
    constexpr auto group = G_KEY_FILE_DESKTOP_GROUP;
    g_autofree char* type = g_key_file_get_string(entry, group, G_KEY_FILE_DESKTOP_KEY_TYPE, nullptr);
    if (!type
        || std::string_view(type) != G_KEY_FILE_DESKTOP_TYPE_APPLICATION
        || g_key_file_get_boolean(entry, group, G_KEY_FILE_DESKTOP_KEY_HIDDEN, nullptr)) {
      return std::nullopt;
    }
    g_autofree char* exec = g_key_file_get_value(entry, group, G_KEY_FILE_DESKTOP_KEY_EXEC, nullptr);
    if (!exec || !*g_strstrip(exec)) {
      return std::nullopt;
    }
    g_autofree char* icon = g_key_file_get_value(entry, group, G_KEY_FILE_DESKTOP_KEY_ICON, nullptr);
    g_autofree char* directory = g_key_file_get_string(entry, group, G_KEY_FILE_DESKTOP_KEY_PATH, nullptr);
    return DesktopFile::LaunchInfo{
        .exec = exec,
        .icon = icon ? icon : "",
        .workingDir = directory ? directory : "",
        .terminal = g_key_file_get_boolean(entry, group, G_KEY_FILE_DESKTOP_KEY_TERMINAL, nullptr) != 0,
        .dbusActivatable = g_key_file_get_boolean(entry, group, G_KEY_FILE_DESKTOP_KEY_DBUS_ACTIVATABLE, nullptr) != 0,
    };
  }

  bool moveWithoutReplacing(const std::filesystem::path& from, const std::filesystem::path& to) {
    return ::syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
  }

  // A cross-filesystem cut cannot use rename. Only remove entries we actually copied, children first.
  struct MoveSource {
    std::filesystem::path path;
    dev_t device;
    ino_t inode;
    timespec modified;
    bool directory;

    bool unchanged(bool removing) const {
      struct stat status{};
      if (::lstat(path.c_str(), &status) != 0 || device != status.st_dev || inode != status.st_ino) {
        return false;
      }
      // Removing children changes the parent directory's timestamp. rmdir still rejects new children.
      return (directory && removing)
          || (modified.tv_sec == status.st_mtim.tv_sec && modified.tv_nsec == status.st_mtim.tv_nsec);
    }
  };

  int stageItem(
      const std::filesystem::path& source, const std::filesystem::path& staged, std::vector<MoveSource>* moved
  ) {
    namespace fs = std::filesystem;
    struct stat status{};
    if (::lstat(source.c_str(), &status) != 0) {
      return errno;
    }
    if (moved) {
      if (!moved->empty() && moved->front().device != status.st_dev) {
        return EXDEV;
      }
      moved->push_back({source, status.st_dev, status.st_ino, status.st_mtim, S_ISDIR(status.st_mode)});
    }
    std::error_code ec;
    if (S_ISDIR(status.st_mode)) {
      if (::mkdir(staged.c_str(), 0700) != 0) {
        return errno;
      }
      for (fs::directory_iterator it(source, ec); !ec && it != fs::directory_iterator{}; it.increment(ec)) {
        if (const auto error = stageItem(it->path(), staged / it->path().filename(), moved)) {
          return error;
        }
      }
      if (!ec && ::chmod(staged.c_str(), status.st_mode & 0777) != 0) {
        return errno;
      }
    } else if (S_ISLNK(status.st_mode)) {
      fs::copy_symlink(source, staged, ec);
    } else if (S_ISREG(status.st_mode)) {
      fs::copy_file(source, staged, ec);
      // A copy is owned by us. Do not turn someone else's launcher into a trusted executable.
      if (!ec && source.extension() == ".desktop" && !trustedLauncher(status)) {
        fs::permissions(
            staged, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::remove, ec
        );
      }
    } else {
      return ENOTSUP;
    }
    if (ec) {
      return ec.value();
    }
    const timespec times[] = {status.st_atim, status.st_mtim};
    if (::utimensat(AT_FDCWD, staged.c_str(), times, AT_SYMLINK_NOFOLLOW) != 0) {
      return errno;
    }
    return 0;
  }

  std::expected<std::filesystem::path, int>
  publishMove(const std::filesystem::path& staged, std::filesystem::path target, const std::vector<MoveSource>& moved) {
    if (!std::ranges::all_of(moved, [](const MoveSource& item) { return item.unchanged(false); })) {
      return std::unexpected(ESTALE);
    }
    if (!moveWithoutReplacing(staged, target)) {
      return std::unexpected(errno);
    }
    for (const auto& item : std::views::reverse(moved)) {
      if (!item.unchanged(true)) {
        return std::unexpected(ESTALE);
      }
      if ((item.directory ? ::rmdir(item.path.c_str()) : ::unlink(item.path.c_str())) != 0) {
        return std::unexpected(errno);
      }
    }
    return target;
  }

  std::expected<std::filesystem::path, int>
  publishNumbered(const std::filesystem::path& target, bool directory, auto publish) {
    auto destination = target;
    for (int copy = 2;; ++copy) {
      if (publish(destination)) {
        return destination;
      }
      if (errno != EEXIST || copy > 10000) {
        return std::unexpected(errno);
      }
      const auto base = directory ? target.filename() : target.stem();
      destination = target.parent_path()
          / std::format("{} ({}){}", base.string(), copy, directory ? "" : target.extension().string());
    }
  }

  void readLauncher(DesktopFile& file, const std::string& language) {
    if (file.name.ends_with(".desktop")) {
      file.name.resize(file.name.size() - std::string_view(".desktop").size());
    }

    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (!loadLauncher(entry, file, LauncherUse::Display)) {
      file.canRename = false;
      return;
    }
    file.launchInfo = readLaunchInfo(entry);
    const char* locale = language.empty() ? nullptr : language.c_str();
    g_autofree char* name =
        g_key_file_get_locale_string(entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, locale, nullptr);
    if (name && *g_strstrip(name)) {
      file.name = name;
      g_autofree char* keyLocale =
          g_key_file_get_locale_for_key(entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, locale);
      if (keyLocale) {
        file.nameLocale = keyLocale;
      }
    }
    g_autofree char* icon =
        g_key_file_get_locale_string(entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, locale, nullptr);
    if (!icon || !*g_strstrip(icon)) {
      return;
    }
    const std::filesystem::path source(icon);
    if (source.is_absolute()) {
      std::error_code ec;
      if (std::filesystem::is_regular_file(source, ec)) {
        file.icons.emplace_back(icon);
      }
    } else if (!source.has_parent_path()) {
      file.icons.emplace_back(icon);
      if (source.extension() == ".png" || source.extension() == ".svg") {
        file.icons.push_back(source.stem());
      }
    }
  }

  std::vector<DesktopFile>
  listFiles(const std::filesystem::path& path, const std::string& language, const std::stop_token& stop) {
    g_autoptr(GFile) folder = g_file_new_for_path(path.c_str());
    g_autoptr(GError) error = nullptr;
    g_autoptr(GFileEnumerator) children = g_file_enumerate_children(
        folder,
        "standard::name,standard::display-name,standard::is-hidden,standard::type,standard::icon,"
        "standard::fast-content-type,thumbnail::path,thumbnail::is-valid",
        G_FILE_QUERY_INFO_NONE, nullptr, &error
    );
    struct Entry {
      DesktopFile file;
      std::string sortKey;
    };
    std::vector<Entry> entries;
    // Desktop Entry locale keys use pt_BR, while Pollen stores pt-BR.
    auto locale = language;
    std::ranges::replace(locale, '-', '_');
    while (children && !stop.stop_requested()) {
      g_autoptr(GFileInfo) info = g_file_enumerator_next_file(children, nullptr, &error);
      if (!info) {
        break;
      }
      const char* name = g_file_info_get_name(info);
      if (!name || name[0] == '.' || g_file_info_get_is_hidden(info)) {
        continue;
      }
      const auto child = path / name;
      // Remember the directory entry itself, including when it is a link. A menu can outlive a folder refresh.
      struct stat status{};
      if (::lstat(child.c_str(), &status) != 0) {
        continue;
      }
      DesktopFile file{
          .path = child,
          .name = g_file_info_get_display_name(info),
          .directory = g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY,
          .symlink = S_ISLNK(status.st_mode),
          .device = status.st_dev,
          .inode = status.st_ino
      };
      if (file.isLauncher()) {
        file.canRename = editableLauncher(status);
        readLauncher(file, locale);
      } else if (S_ISREG(status.st_mode)) {
        const char* type = g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE);
        const std::string_view mime = type ? type : "";
        const auto modified =
            std::chrono::seconds(status.st_mtim.tv_sec) + std::chrono::nanoseconds(status.st_mtim.tv_nsec);
        if (mime.starts_with("image/")) {
          file.preview = DesktopFile::Preview{child.string(), modified};
        } else if (mime.starts_with("video/")) {
          const auto* cached = g_file_info_get_attribute_boolean(info, G_FILE_ATTRIBUTE_THUMBNAIL_IS_VALID)
              ? g_file_info_get_attribute_byte_string(info, G_FILE_ATTRIBUTE_THUMBNAIL_PATH)
              : nullptr;
          file.preview = DesktopFile::Preview{cached ? cached : "", modified};
        }
      }
      if (auto* icon = g_file_info_get_icon(info); G_IS_THEMED_ICON(icon)) {
        for (const auto* names = g_themed_icon_get_names(G_THEMED_ICON(icon)); names && *names; ++names) {
          file.icons.emplace_back(*names);
        }
      }
      g_autofree char* key = g_utf8_collate_key_for_filename(file.name.c_str(), -1);
      entries.push_back({std::move(file), key});
    }
    if (error) {
      kLog.warn("cannot read desktop folder '{}': {}", path.string(), error->message);
    }
    if (stop.stop_requested()) {
      return {};
    }
    std::ranges::sort(entries, [](const Entry& a, const Entry& b) {
      if (a.file.directory != b.file.directory) {
        return a.file.directory;
      }
      return a.sortKey == b.sortKey ? a.file.path < b.file.path : a.sortKey < b.sortKey;
    });
    std::vector<DesktopFile> files;
    files.reserve(entries.size());
    for (auto& entry : entries) {
      files.push_back(std::move(entry.file));
    }
    return files;
  }
} // namespace

std::expected<std::filesystem::path, int> DesktopFile::rename(std::string newName) const {
  if (!canRename) {
    return std::unexpected(EACCES);
  }
  if (newName == name) {
    return path;
  }
  constexpr std::string_view suffix = ".desktop";
  if (isLauncher() && newName.ends_with(suffix)) {
    newName.resize(newName.size() - suffix.size());
  }
  const auto native = nativeName(newName);
  if (!native) {
    return std::unexpected(native.error());
  }
  auto next = path.parent_path() / *native;
  if (!sameItem(*this)) {
    return std::unexpected(ESTALE);
  }
  g_autofree char* data = nullptr;
  gsize length = 0;
  if (isLauncher()) {
    next += suffix;
    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (!loadLauncher(entry, *this, LauncherUse::Rename)) {
      return std::unexpected(EACCES);
    }
    g_key_file_set_string(entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, newName.c_str());
    if (!nameLocale.empty()) {
      g_key_file_set_locale_string(
          entry, G_KEY_FILE_DESKTOP_GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, nameLocale.c_str(), newName.c_str()
      );
    }
    data = g_key_file_to_data(entry, &length, nullptr);
    if (!data || length > kMaxLauncherBytes) {
      return std::unexpected(EFBIG);
    }
  }
  if (next != path && !moveWithoutReplacing(path, next)) {
    return std::unexpected(errno);
  }
  if (data) {
    // Reserve the destination before changing Name. Never edit a colliding shortcut or follow a replaced link.
    struct stat status{};
    if (::lstat(next.c_str(), &status) != 0 || device != status.st_dev || inode != status.st_ino) {
      return std::unexpected(ESTALE);
    }
    g_autoptr(GError) error = nullptr;
    if (!editableLauncher(status)
        || !g_file_set_contents_full(
            next.c_str(), data, static_cast<gssize>(length), G_FILE_SET_CONTENTS_CONSISTENT, status.st_mode & 0777,
            &error
        )) {
      if (error) {
        kLog.warn("cannot update shortcut '{}': {}", next.string(), error->message);
      }
      if (next != path && !moveWithoutReplacing(next, path)) {
        kLog.warn("cannot restore shortcut '{}': {}", path.string(), g_strerror(errno));
      }
      return std::unexpected(EIO);
    }
  }
  return next;
}

std::optional<std::string> DesktopFile::trash() const {
  if (!sameItem(*this)) {
    return g_strerror(ESTALE);
  }
  g_autoptr(GFile) file = g_file_new_for_path(path.c_str());
  g_autoptr(GError) error = nullptr;
  if (!g_file_trash(file, nullptr, &error)) {
    return error->message;
  }
  return std::nullopt;
}

bool DesktopFile::isAppShortcut() const {
  // A copied launcher can have a new filename and localized name. Match its launch details instead.
  return launchInfo && std::ranges::any_of(desktopEntries(), [this](const DesktopEntry& app) {
           return app.exec == launchInfo->exec
               && app.icon == launchInfo->icon
               && app.workingDir == launchInfo->workingDir
               && app.terminal == launchInfo->terminal
               && app.dbusActivatable == launchInfo->dbusActivatable
               && app.path != path;
         });
}

std::optional<DesktopEntry> DesktopFile::application() const {
  g_autoptr(GKeyFile) entry = g_key_file_new();
  if (!isLauncher() || !loadLauncher(entry, *this, LauncherUse::Launch)) {
    return std::nullopt;
  }
  auto info = readLaunchInfo(entry);
  if (!info) {
    return std::nullopt;
  }
  return DesktopEntry{
      .id = path.stem().string(),
      .path = path.string(),
      .name = name,
      .exec = std::move(info->exec),
      .workingDir = std::move(info->workingDir),
      .terminal = info->terminal,
      .dbusActivatable = info->dbusActivatable,
  };
}

DesktopFolder::DesktopFolder(std::function<void()> changed) : m_changed(std::move(changed)) {}

std::expected<std::filesystem::path, int> DesktopFolder::createFolder(const std::string& name) {
  const auto native = nativeName(name);
  if (!native) {
    return std::unexpected(native.error());
  }
  auto desktop = writableDesktop();
  if (!desktop) {
    return desktop;
  }
  auto path = *desktop / *native;
  if (::mkdir(path.c_str(), 0777) != 0) {
    return std::unexpected(errno);
  }
  return path;
}

std::expected<std::filesystem::path, int>
DesktopFolder::paste(const std::filesystem::path& source, FileTransferAction action) {
  namespace fs = std::filesystem;
  if (!source.is_absolute() || !source.has_filename() || source.filename() == "." || source.filename() == "..") {
    return std::unexpected(EINVAL);
  }
  auto desktop = writableDesktop();
  if (!desktop) {
    return desktop;
  }
  auto target = *desktop / source.filename();
  const bool cut = action == FileTransferAction::Move;
  if (cut) {
    if (moveWithoutReplacing(source, target)) {
      return target;
    }
    if (errno != EXDEV) {
      return std::unexpected(errno);
    }
    struct stat existing{};
    if (::lstat(target.c_str(), &existing) == 0) {
      return std::unexpected(EEXIST);
    }
    if (errno != ENOENT) {
      return std::unexpected(errno);
    }
  }

  std::error_code ec;
  const bool link = action == FileTransferAction::Link;
  const auto status = link ? fs::status(source, ec) : fs::symlink_status(source, ec);
  if (ec) {
    return std::unexpected(ec.value());
  }
  const bool directory = fs::is_directory(status);
  if (link) {
    if (!directory && !fs::is_regular_file(status)) {
      return std::unexpected(ENOTSUP);
    }
    // symlink creates the entry atomically and never replaces an existing name.
    return publishNumbered(target, directory, [&](const auto& path) {
      return ::symlink(source.c_str(), path.c_str()) == 0;
    });
  }
  if (directory) {
    const auto resolved = fs::canonical(source, ec);
    if (ec || std::ranges::mismatch(resolved, *desktop).in1 == resolved.end()) {
      return std::unexpected(ec ? ec.value() : EINVAL);
    }
  }
  // Copy into a private directory on the destination filesystem, then publish the whole item at once.
  auto temporary = (*desktop / ".pollen-paste-XXXXXX").string();
  if (!::mkdtemp(temporary.data())) {
    return std::unexpected(errno);
  }
  const auto staged = fs::path(temporary) / "item";
  std::vector<MoveSource> moved;
  const int error = stageItem(source, staged, cut ? &moved : nullptr);
  auto result = error ? std::unexpected(error)
      : cut ? publishMove(staged, target, moved)
            : publishNumbered(target, directory, [&](const auto& path) { return moveWithoutReplacing(staged, path); });
  fs::remove_all(temporary, ec);
  if (ec) {
    kLog.warn("cannot remove temporary paste folder '{}': {}", temporary, ec.message());
  }
  return result;
}

std::expected<std::filesystem::path, int> DesktopFolder::addShortcut(const std::filesystem::path& source) {
  const DesktopFile file{.path = source};
  if (!file.isLauncher() || source.filename().native().starts_with('.')) {
    return std::unexpected(EINVAL);
  }
  g_autoptr(GKeyFile) entry = g_key_file_new();
  const auto data = loadLauncher(entry, file, LauncherUse::Copy);
  if (!data) {
    return std::unexpected(data.error());
  }
  if (!readLaunchInfo(entry)) {
    return std::unexpected(EINVAL);
  }

  auto folder = writableDesktop();
  if (!folder) {
    return folder;
  }

  // Publish only the complete, validated bytes. The folder watcher ignores the hidden temporary file.
  auto temporary = (*folder / ".pollen-shortcut-XXXXXX").string();
  const int fd = ::mkostemp(temporary.data(), O_CLOEXEC);
  if (fd < 0) {
    return std::unexpected(errno);
  }
  const auto written = ::write(fd, data->data(), data->size());
  int error = 0;
  if (written != static_cast<ssize_t>(data->size())) {
    error = written < 0 ? errno : EIO;
  } else if (::fchmod(fd, S_IRWXU) != 0) {
    error = errno;
  }
  if (::close(fd) != 0 && !error) {
    error = errno;
  }
  if (!error) {
    const std::filesystem::path staged(temporary);
    auto result = publishNumbered(*folder / source.filename(), false, [&](const auto& path) {
      return moveWithoutReplacing(staged, path);
    });
    if (result) {
      return result;
    }
    error = result.error();
  }
  if (::unlink(temporary.c_str()) != 0) {
    kLog.warn("cannot remove temporary shortcut '{}': {}", temporary, g_strerror(errno));
  }
  return std::unexpected(error);
}

void DesktopFolder::configure(bool enabled, std::string_view language) {
  if (enabled) {
    if (!m_inotify || m_language != language) {
      m_language = language;
      watchFolder();
    }
    return;
  }
  if (!m_inotify) {
    return;
  }
  m_refresh.stop();
  m_inotify.reset();
  m_path.clear();
  m_rescan = false;
  replace({});
}

void DesktopFolder::watchFolder() {
  m_inotify = std::make_unique<Inotify>();
  m_configWatch = m_inotify->watch(g_get_user_config_dir(), kWatch | IN_CLOSE_WRITE);
  m_path = desktopPath();
  m_missing.clear();
  m_folderWatch.reset();
  if (!m_path.empty()) {
    // A user may create the Desktop folder after enabling icons.
    auto parent = m_path;
    std::error_code ec;
    while (parent.has_relative_path() && !std::filesystem::is_directory(parent, ec)) {
      m_missing = parent.filename();
      parent = parent.parent_path();
    }
    m_folderWatch = m_inotify->watch(parent, kWatch | IN_ATTRIB | IN_CLOSE_WRITE);
  }
  scan();
}

void DesktopFolder::scan() {
  if (m_scanning) {
    m_rescan = true;
    return;
  }
  if (m_path.empty() || !m_missing.empty()) {
    replace({});
    return;
  }
  m_scanning = true;
  m_worker = std::jthread([this, path = m_path, language = m_language](const std::stop_token& stop) {
    auto files = listFiles(path, language, stop);
    DeferredCall::callLater([this, path, language, stop, files = std::move(files)] mutable {
      // Destroying the jthread requests stop, including when completion is already queued.
      if (stop.stop_requested()) {
        return;
      }
      m_scanning = false;
      if (m_path == path && m_language == language) {
        replace(std::move(files));
      }
      if (std::exchange(m_rescan, false)) {
        scan();
      }
    });
  });
}

void DesktopFolder::replace(std::vector<DesktopFile> files) {
  if (files != m_files) {
    m_files = std::move(files);
    m_changed();
  }
}

void DesktopFolder::doAddPollFds(std::vector<pollfd>& fds) {
  fds.push_back({.fd = m_inotify ? m_inotify->fd() : -1, .events = POLLIN});
}

void DesktopFolder::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
  const auto& fd = fds[startIdx];
  if (!m_inotify || fd.fd != m_inotify->fd() || !(fd.revents & POLLIN)) {
    return;
  }
  bool rewatch = false;
  bool changed = false;
  m_inotify->drain([&](const inotify_event* event) {
    const std::string_view name = event->len ? event->name : "";
    if ((event->mask & (IN_Q_OVERFLOW | IN_MOVE_SELF | IN_DELETE_SELF))
        || (event->wd == m_configWatch && name == "user-dirs.dirs")) {
      rewatch = true;
    } else if (event->wd == m_folderWatch) {
      if (m_missing.empty()) {
        changed = true;
      } else if (name == m_missing) {
        rewatch = true;
      }
    }
  });
  if (rewatch) {
    m_refresh.stop();
    watchFolder();
  } else if (changed && !m_refresh.active()) {
    m_refresh.start(std::chrono::milliseconds(80), [this] { scan(); });
  }
}
