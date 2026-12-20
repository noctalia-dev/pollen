#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class DirectoryScanner {
public:
  static bool isImagePath(const std::filesystem::path& path);

  // Include SVG for pickers that also accept vector art.
  static std::vector<std::string> imageExtensionFilter(bool includeSvg);

private:
  static std::string normalizeExtension(std::string_view extension);
};
