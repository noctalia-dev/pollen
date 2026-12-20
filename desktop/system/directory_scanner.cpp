#include "system/directory_scanner.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace {

  // Canonical raster image extensions: lowercase, dot-prefixed.
  constexpr std::array<std::string_view, 10> kImageExtensions = {
      ".jpg", ".jpeg", ".png", ".webp", ".jxl", ".bmp", ".gif", ".heic", ".heif", ".avif",
  };

} // namespace

bool DirectoryScanner::isImagePath(const std::filesystem::path& path) {
  const std::string ext = normalizeExtension(path.extension().string());
  return std::ranges::contains(kImageExtensions, ext);
}

std::vector<std::string> DirectoryScanner::imageExtensionFilter(bool includeSvg) {
  std::vector<std::string> out;
  out.reserve(kImageExtensions.size() + (includeSvg ? 1U : 0U));
  for (std::string_view ext : kImageExtensions) {
    out.emplace_back(ext);
  }
  if (includeSvg) {
    out.emplace_back(".svg");
  }
  return out;
}

std::string DirectoryScanner::normalizeExtension(std::string_view extension) {
  if (extension.empty()) {
    return {};
  }

  std::string out;
  out.reserve(extension.size() + 1);
  if (extension.front() != '.') {
    out.push_back('.');
  }
  for (char ch : extension) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }
  return out;
}
