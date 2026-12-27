#include "auth/session_user.h"
#include "login/config.h"
#include "login/config_file.h"
#include "login/files.h"
#include "login/shared.h"

#include <algorithm>
#include <fcntl.h>
#include <format>
#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace greeter {
  namespace {
    namespace fs = std::filesystem;
    std::string historyName(uid_t account) { return std::format("{}.session", account); }
  } // namespace

  bool SessionPreferences::validId(std::string_view id) {
    return !id.empty()
        && id.size() <= files::maxId
        && g_utf8_validate(id.data(), static_cast<gssize>(id.size()), nullptr)
        && std::ranges::none_of(id, [](unsigned char ch) { return ch < ' ' || ch == '/' || ch == 0x7f; });
  }

  int SessionPreferences::historyDirectory(bool create) const {
    if (m_historyRoot.empty()) {
      return -1;
    }
    const auto uid = ::getuid();
    if (m_dedicated) {
      // Only use the private directory provisioned by the package. Never take over existing state (login_test).
      return files::openDirectory(AT_FDCWD, m_historyRoot.c_str(), uid, 0700, ::getgid());
    }
    g_autofd int directory = files::openDirectory(AT_FDCWD, m_historyRoot.c_str(), uid);
    constexpr std::pair<const char*, mode_t> parts[]{{".local", 0}, {"state", 0}, {"pollen-greeter", 0700}};
    for (const auto& [part, mode] : parts) {
      if (directory < 0 || (create && ::mkdirat(directory, part, 0700) != 0 && errno != EEXIST)) {
        return -1;
      }
      const int next = files::openDirectory(directory, part, uid, mode);
      ::close(directory);
      directory = next;
    }
    return std::exchange(directory, -1);
  }

  LoginConfig LoginConfig::load() {
    if (::getuid() == 0) {
      return load(files::configPath, 0, {}, {}, sharedDirectory);
    }
#ifdef POLLEN_GREETER_STATE_DIR
    return load(files::configPath, 0, {}, POLLEN_GREETER_STATE_DIR, sharedDirectory);
#else
    return load(files::configPath, 0, sessionUser(nullptr, UserField::Home), {}, sharedDirectory);
#endif
  }

  LoginConfig LoginConfig::load(
      const fs::path& config, uid_t configOwner, const fs::path& home, const fs::path& state, const fs::path& shared
  ) {
    LoginConfig result;
    const auto file = ConfigFile::read(config, configOwner);
    // An unreadable policy must never redirect history to another directory.
    if (file && (!home.empty() || !state.empty())) {
      result.sessions.m_dedicated = !file->stateDir.empty() || !state.empty();
      result.sessions.m_historyRoot =
          file->stateDir.empty() ? files::historyPath(state.empty() ? home : state) : file->stateDir;
    }
    if (!shared.empty()) {
      if (auto copy = Shared::read(shared, configOwner)) {
        result.appearance = std::move(copy->appearance);
        result.pointer = Shared::readPointer(shared, configOwner);
      }
    }
    const ConfigFile defaults;
    result.apply(file ? *file : defaults, configOwner);
    return result;
  }

  std::size_t SessionPreferences::select(std::span<const Session> available, std::optional<uid_t> account) const {
    if (available.empty()) {
      return 0;
    }
    std::string remembered;
    if (account) {
      g_autofd int directory = historyDirectory(false);
      if (directory >= 0) {
        auto id = files::readFile(directory, historyName(*account).c_str(), ::getuid(), files::File::History);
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
    g_autofd int directory = historyDirectory(true);
    if (directory < 0) {
      return false;
    }
    const auto name = historyName(account);
    const auto current = files::readFile(directory, name.c_str(), ::getuid(), files::File::History);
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
