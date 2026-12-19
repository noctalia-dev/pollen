#include "system/icons/icon_theme_cache.h"

#include "core/log.h"

#include <algorithm>
#include <format>
#include <limits>
#include <system_error>

namespace fs = std::filesystem;

namespace {

  constexpr Logger kLog("icon-resolver");

  constexpr std::string_view kFileName = "icon-theme.cache";
  constexpr std::uint16_t kMajorVersion = 1;
  constexpr std::uint16_t kMinorVersion = 0;
  constexpr std::uint32_t kNoEntry = 0xFFFFFFFF;
  constexpr std::size_t kOffsetSize = sizeof(std::uint32_t);
  constexpr std::size_t kMajorVersionField = 0;
  constexpr std::size_t kMinorVersionField = 2;
  constexpr std::size_t kHashTableField = 4;
  constexpr std::size_t kDirectoryListField = 8;
  constexpr std::size_t kEntryChainField = 0;
  constexpr std::size_t kEntryNameField = 4;
  constexpr std::size_t kEntryImageListField = 8;
  constexpr std::size_t kImageSize = 8;
  constexpr std::size_t kImageFlagsField = 2;

} // namespace

IconThemeCache::IconThemeCache(MappedFile file, fs::file_time_type mtime)
    : m_file(std::move(file)), m_data(g_mapped_file_get_contents(m_file.get()), g_mapped_file_get_length(m_file.get())),
      m_mtime(mtime) {}

std::shared_ptr<const IconThemeCache> IconThemeCache::load(const std::string& themeRoot) {
  std::error_code ec;
  const fs::path path = fs::canonical(std::format("{}/{}", themeRoot, kFileName), ec);
  if (ec) {
    return nullptr;
  }
  // In a theme merged from several packages, the cache may be a symlink to one package's cache,
  // which only lists that package's icons.
  const fs::path root = fs::canonical(themeRoot, ec);
  if (ec || path.parent_path() != root) {
    return nullptr;
  }
  const auto mtime = fs::last_write_time(path, ec);
  if (ec) {
    return nullptr;
  }
  GError* error = nullptr;
  MappedFile file(g_mapped_file_new(path.c_str(), FALSE, &error), &g_mapped_file_unref);
  if (file == nullptr) {
    kLog.warn("failed to map icon cache '{}': {}", path.string(), error->message);
    g_error_free(error);
    return nullptr;
  }
  auto cache = std::make_shared<IconThemeCache>(std::move(file), mtime);
  // Unlisted directories are treated as empty, so the directory list has to be readable in full.
  if (cache->read16(kMajorVersionField) != kMajorVersion
      || cache->read16(kMinorVersionField) != kMinorVersion
      || !cache->readDirectories()) {
    kLog.warn("invalid icon cache '{}'", path.string());
    return nullptr;
  }
  return cache;
}

std::optional<std::uint16_t> IconThemeCache::directoryIndex(std::string_view subdir) const {
  const auto it = std::ranges::find(m_directories, subdir);
  if (it == m_directories.end()) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(it - m_directories.begin());
}

bool IconThemeCache::hasImage(std::string_view iconName, std::uint16_t directory, std::uint16_t formatFlag) const {
  const auto table = read32(kHashTableField);
  const auto buckets = table ? read32(*table) : std::nullopt;
  if (!buckets || *buckets == 0) {
    return false;
  }
  auto entry = read32(*table + kOffsetSize * (1 + nameHash(iconName) % *buckets));
  // Every entry takes several bytes, so more steps than bytes means the chain loops.
  for (std::size_t steps = 0; entry && *entry != kNoEntry && steps < m_data.size(); ++steps) {
    const auto nameOffset = read32(*entry + kEntryNameField);
    const auto name = nameOffset ? stringAt(*nameOffset) : std::nullopt;
    if (name == iconName) {
      return (imageFlags(*entry, directory).value_or(0) & formatFlag) != 0;
    }
    entry = read32(*entry + kEntryChainField);
  }
  return false;
}

// Matches GTK's icon_name_hash(), which hashes the name as signed chars.
std::uint32_t IconThemeCache::nameHash(std::string_view name) {
  std::uint32_t hash = 0;
  for (const char c : name) {
    hash = (hash << 5) - hash + static_cast<std::uint32_t>(static_cast<signed char>(c));
  }
  return hash;
}

bool IconThemeCache::readDirectories() {
  const auto list = read32(kDirectoryListField);
  const auto count = list ? read32(*list) : std::nullopt;
  // Images reference directories by a 16-bit index.
  if (!count || *count > std::numeric_limits<std::uint16_t>::max() + std::size_t{1}) {
    return false;
  }
  for (std::size_t i = 0; i < *count; ++i) {
    const auto nameOffset = read32(*list + kOffsetSize * (i + 1));
    const auto name = nameOffset ? stringAt(*nameOffset) : std::nullopt;
    if (!name) {
      return false;
    }
    m_directories.push_back(*name);
  }
  return true;
}

std::optional<std::uint16_t> IconThemeCache::imageFlags(std::size_t entry, std::uint16_t directory) const {
  const auto images = read32(entry + kEntryImageListField);
  const auto count = images ? read32(*images) : std::nullopt;
  if (!count) {
    return std::nullopt;
  }
  for (std::size_t i = 0; i < *count; ++i) {
    const std::size_t image = *images + kOffsetSize + kImageSize * i;
    const auto imageDirectory = read16(image);
    if (!imageDirectory) {
      return std::nullopt;
    }
    if (*imageDirectory == directory) {
      return read16(image + kImageFlagsField);
    }
  }
  return std::nullopt;
}

std::optional<std::uint16_t> IconThemeCache::read16(std::size_t offset) const {
  if (offset > m_data.size() || m_data.size() - offset < sizeof(std::uint16_t)) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(byteAt(offset) << 8 | byteAt(offset + 1));
}

std::optional<std::uint32_t> IconThemeCache::read32(std::size_t offset) const {
  if (offset > m_data.size() || m_data.size() - offset < sizeof(std::uint32_t)) {
    return std::nullopt;
  }
  return byteAt(offset) << 24 | byteAt(offset + 1) << 16 | byteAt(offset + 2) << 8 | byteAt(offset + 3);
}

std::optional<std::string_view> IconThemeCache::stringAt(std::size_t offset) const {
  const auto end = offset < m_data.size() ? m_data.find('\0', offset) : std::string_view::npos;
  if (end == std::string_view::npos) {
    return std::nullopt;
  }
  return m_data.substr(offset, end - offset);
}
