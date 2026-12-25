#pragma once

#include "core/inotify/inotify.h"
#include "core/poll_source.h"
#include "core/timer_manager.h"
#include "icons/desktop_entry.h"
#include "shell/clipboard/clipboard_files.h"

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct DesktopFile {
  struct Preview {
    std::string path;
    std::chrono::nanoseconds modified;
    bool operator==(const Preview&) const = default;
  };
  struct LaunchInfo {
    std::string exec;
    std::string icon;
    std::string workingDir;
    bool terminal;
    bool dbusActivatable;

    bool operator==(const LaunchInfo&) const = default;
  };

  std::filesystem::path path;
  std::string name;
  std::vector<std::string> icons;
  bool directory = false;
  bool symlink = false;
  std::uint64_t device = 0;
  std::uint64_t inode = 0;
  bool canRename = true;
  std::string nameLocale;
  std::optional<LaunchInfo> launchInfo;
  std::optional<Preview> preview;

  bool isLauncher() const { return !directory && path.extension() == ".desktop"; }
  bool isAppShortcut() const;
  std::optional<DesktopEntry> application() const;
  std::expected<std::filesystem::path, int> rename(std::string newName) const;
  std::optional<std::string> trash() const;
  bool operator==(const DesktopFile&) const = default;
};

class DesktopFolder final : public PollSource {
public:
  explicit DesktopFolder(std::function<void()> changed);
  void configure(bool enabled, std::string_view language);
  const std::vector<DesktopFile>& files() const { return m_files; }
  static std::expected<std::filesystem::path, int> createFolder(const std::string& name);
  static std::expected<std::filesystem::path, int>
  paste(const std::filesystem::path& source, FileTransferAction action);
  static std::expected<std::filesystem::path, int> addShortcut(const std::filesystem::path& source);

  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

private:
  void doAddPollFds(std::vector<pollfd>& fds) override;
  void watchFolder();
  void scan();
  void replace(std::vector<DesktopFile> files);

  std::function<void()> m_changed;
  std::vector<DesktopFile> m_files;
  std::filesystem::path m_path;
  std::string m_missing;
  std::string m_language;
  std::optional<int> m_configWatch;
  std::optional<int> m_folderWatch;
  std::unique_ptr<Inotify> m_inotify;
  Timer m_refresh;
  bool m_scanning = false;
  bool m_rescan = false;
  std::jthread m_worker;
};
