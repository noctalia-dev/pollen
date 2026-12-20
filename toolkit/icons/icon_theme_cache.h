#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <glib.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Reader for the icon-theme.cache written by gtk-update-icon-cache (big-endian records linked by offsets).
class IconThemeCache {
public:
  using MappedFile = std::unique_ptr<GMappedFile, decltype(&g_mapped_file_unref)>;

  IconThemeCache(MappedFile file, std::filesystem::file_time_type mtime);

  static std::shared_ptr<const IconThemeCache> load(const std::string& themeRoot);

  std::filesystem::file_time_type mtime() const noexcept { return m_mtime; }
  std::optional<std::uint16_t> directoryIndex(std::string_view subdir) const;
  bool hasImage(std::string_view iconName, std::uint16_t directory, std::uint16_t formatFlag) const;

private:
  static std::uint32_t nameHash(std::string_view name);
  bool readDirectories();
  std::optional<std::uint16_t> imageFlags(std::size_t entry, std::uint16_t directory) const;
  std::optional<std::uint16_t> read16(std::size_t offset) const;
  std::optional<std::uint32_t> read32(std::size_t offset) const;
  std::uint32_t byteAt(std::size_t offset) const { return static_cast<unsigned char>(m_data[offset]); }
  std::optional<std::string_view> stringAt(std::size_t offset) const;

  MappedFile m_file;
  std::string_view m_data;
  std::filesystem::file_time_type m_mtime;
  std::vector<std::string_view> m_directories;
};
