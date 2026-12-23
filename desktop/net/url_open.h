#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace net {
  std::optional<std::string> fileUri(const std::filesystem::path& path);

  // False if not queued. A later launch failure calls onFailure on the main thread instead of logging GIO details.
  bool
  openInBrowser(const std::string& url, const std::string& activationToken = {}, std::function<void()> onFailure = {});

  // Opens a local file with its default application. Returns false for an empty or relative path.
  bool openFile(const std::filesystem::path& path, const std::string& activationToken = {});

  // Shows a local file selected in the file manager (org.freedesktop.FileManager1.ShowItems), falling
  // back to opening its parent folder. Returns false for an empty or relative path.
  bool revealFile(const std::filesystem::path& path, const std::string& activationToken = {});

} // namespace net
