#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class FileTransferAction { Copy, Move, Link };

struct ClipboardFiles {
  static constexpr char uriList[] = "text/uri-list";
  static constexpr char gnome[] = "x-special/gnome-copied-files";
  static constexpr char kdeCut[] = "application/x-kde-cutselection";
  static constexpr std::size_t maxBytes = 1024 * 1024;
  static constexpr std::size_t maxFiles = 4096;

  std::vector<std::filesystem::path> paths;
  bool cut = false;

  std::optional<std::string> encode(std::string_view mime) const;
  static std::string preferred(const std::vector<std::string>& offered);
  static std::optional<ClipboardFiles> parse(std::string_view mime, std::string_view bytes, bool kdeMove = false);
};
