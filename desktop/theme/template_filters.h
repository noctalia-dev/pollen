#pragma once

#include "theme/color.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pure color, string, and expression filter functions used by TemplateEngine.
namespace noctalia::theme::filters {

  struct RichColor {
    Color color;
    double alpha = 1.0;
  };

  struct Lab {
    double l = 0.0;
    double a = 0.0;
    double b = 0.0;
  };

  struct CompareColorEntry {
    std::string name;
    std::string color;
  };

  Lab rgbToLab(const Color& c);
  double labDistance(const Lab& a, const Lab& b);
  std::string formatColor(const RichColor& color, std::string_view formatType);
  std::vector<std::string> splitPipes(std::string_view expr);
  std::pair<std::string, std::optional<std::string>> parseFilter(std::string filterStr);
  double parseNumber(const std::optional<std::string>& arg, double fallback = 0.0);
  std::string applyReplace(const std::string& value, const std::optional<std::string>& arg);
  std::string toCamelCase(const std::string& value);
  std::string toPascalCase(const std::string& value);
  std::string joinLower(const std::string& value, std::string_view sep);
  std::string findClosestColor(std::string_view compareTo, const std::vector<CompareColorEntry>& colors);
  RichColor applyColorArgFilter(RichColor value, const std::string& name, const std::optional<std::string>& arg);
  RichColor applyColorFilter(RichColor color, const std::string& name, const std::optional<std::string>& arg);

} // namespace noctalia::theme::filters
