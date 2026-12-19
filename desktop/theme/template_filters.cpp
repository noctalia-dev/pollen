#include "theme/template_filters.h"

#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <regex>
#include <stdexcept>

namespace {

  double linearize(int c) {
    const double n = static_cast<double>(c) / 255.0;
    if (n <= 0.04045) {
      return n / 12.92;
    }
    return std::pow((n + 0.055) / 1.055, 2.4);
  }

  double labF(double t) {
    if (t > 0.008856) {
      return std::cbrt(t);
    }
    return (903.3 * t + 16.0) / 116.0;
  }

  std::vector<std::string> splitWords(std::string s) {
    s = std::regex_replace(s, std::regex(R"(([a-z])([A-Z]))"), "$1_$2");
    std::vector<std::string> out;
    std::string current;
    for (char ch : s) {
      if (std::isalnum(static_cast<unsigned char>(ch))) {
        current.push_back(ch);
      } else if (!current.empty()) {
        out.push_back(current);
        current.clear();
      }
    }
    if (!current.empty()) {
      out.push_back(current);
    }
    return out;
  }

} // namespace

namespace noctalia::theme::filters {

  Lab rgbToLab(const Color& c) {
    constexpr double kWhiteX = 95.047;
    constexpr double kWhiteY = 100.0;
    constexpr double kWhiteZ = 108.883;
    const double lr = linearize(c.r);
    const double lg = linearize(c.g);
    const double lb = linearize(c.b);
    const double x = (0.4124564 * lr + 0.3575761 * lg + 0.1804375 * lb) * 100.0;
    const double y = (0.2126729 * lr + 0.7151522 * lg + 0.0721750 * lb) * 100.0;
    const double z = (0.0193339 * lr + 0.1191920 * lg + 0.9503041 * lb) * 100.0;
    const double fx = labF(x / kWhiteX);
    const double fy = labF(y / kWhiteY);
    const double fz = labF(z / kWhiteZ);
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
  }

  double labDistance(const Lab& a, const Lab& b) {
    const double dl = a.l - b.l;
    const double da = a.a - b.a;
    const double db = a.b - b.b;
    return std::sqrt(dl * dl + da * da + db * db);
  }

  std::string formatColor(const RichColor& color, std::string_view formatType) {
    if (formatType == "hex") {
      return color.color.toHex();
    }
    if (formatType == "hex_stripped") {
      std::string out = color.color.toHex();
      if (!out.empty() && out.front() == '#') {
        out.erase(out.begin());
      }
      return out;
    }
    if (formatType == "rgb") {
      return "rgb("
          + std::to_string(color.color.r)
          + ", "
          + std::to_string(color.color.g)
          + ", "
          + std::to_string(color.color.b)
          + ")";
    }
    if (formatType == "rgb_csv") {
      return std::to_string(color.color.r) + "," + std::to_string(color.color.g) + "," + std::to_string(color.color.b);
    }
    if (formatType == "rgba") {
      return "rgba("
          + std::to_string(color.color.r)
          + ", "
          + std::to_string(color.color.g)
          + ", "
          + std::to_string(color.color.b)
          + ", "
          + StringUtils::formatDotDecimal(color.alpha)
          + ")";
    }
    auto [h, s, l] = color.color.toHsl();
    if (formatType == "hsl") {
      return "hsl("
          + std::to_string(static_cast<int>(h))
          + ", "
          + std::to_string(static_cast<int>(s * 100.0))
          + "%, "
          + std::to_string(static_cast<int>(l * 100.0))
          + "%)";
    }
    if (formatType == "hsla") {
      return "hsla("
          + std::to_string(static_cast<int>(h))
          + ", "
          + std::to_string(static_cast<int>(s * 100.0))
          + "%, "
          + std::to_string(static_cast<int>(l * 100.0))
          + "%, "
          + StringUtils::formatDotDecimal(color.alpha)
          + ")";
    }
    if (formatType == "hue") {
      return std::to_string(static_cast<int>(h));
    }
    if (formatType == "saturation") {
      return std::to_string(static_cast<int>(s * 100.0));
    }
    if (formatType == "lightness") {
      return std::to_string(static_cast<int>(l * 100.0));
    }
    if (formatType == "red") {
      return std::to_string(color.color.r);
    }
    if (formatType == "green") {
      return std::to_string(color.color.g);
    }
    if (formatType == "blue") {
      return std::to_string(color.color.b);
    }
    if (formatType == "alpha") {
      return StringUtils::formatDotDecimal(color.alpha);
    }
    return color.color.toHex();
  }

  std::vector<std::string> splitPipes(std::string_view expr) {
    std::vector<std::string> parts;
    std::string current;
    bool inQuotes = false;
    char quoteChar = '\0';
    for (char ch : expr) {
      if ((ch == '"' || ch == '\'') && !inQuotes) {
        inQuotes = true;
        quoteChar = ch;
        current.push_back(ch);
      } else if (ch == quoteChar && inQuotes) {
        inQuotes = false;
        quoteChar = '\0';
        current.push_back(ch);
      } else if (ch == '|' && !inQuotes) {
        parts.push_back(current);
        current.clear();
      } else {
        current.push_back(ch);
      }
    }
    if (!current.empty()) {
      parts.push_back(current);
    }
    return parts;
  }

  std::pair<std::string, std::optional<std::string>> parseFilter(std::string filterStr) {
    filterStr = StringUtils::trim(filterStr);
    std::smatch match;
    if (std::regex_match(filterStr, match, std::regex(R"(^([a-z_]+)\s*:\s*(.+)$)"))) {
      return {match[1].str(), StringUtils::trim(match[2].str())};
    }
    const size_t space = filterStr.find_first_of(" \t");
    if (space == std::string::npos) {
      return {filterStr, std::nullopt};
    }
    return {StringUtils::trim(filterStr.substr(0, space)), StringUtils::trim(filterStr.substr(space + 1))};
  }

  double parseNumber(const std::optional<std::string>& arg, double fallback) {
    if (!arg) {
      return fallback;
    }
    if (const auto value = StringUtils::parseDotDecimal<double>(*arg)) {
      return *value;
    }
    throw std::invalid_argument("invalid numeric filter argument");
  }

  std::string applyReplace(const std::string& value, const std::optional<std::string>& arg) {
    if (!arg) {
      return value;
    }
    std::smatch match;
    if (std::regex_match(*arg, match, std::regex(R"REGEX("([^"]*?)"\s*,\s*"([^"]*?)")REGEX"))) {
      return StringUtils::replaceAll(value, match[1].str(), match[2].str());
    }
    if (std::regex_match(*arg, match, std::regex(R"REGEX('([^']*?)'\s*,\s*'([^']*?)')REGEX"))) {
      return StringUtils::replaceAll(value, match[1].str(), match[2].str());
    }
    return value;
  }

  std::string toCamelCase(const std::string& value) {
    auto words = splitWords(value);
    if (words.empty()) {
      return value;
    }
    std::string out = StringUtils::toLower(words.front());
    for (size_t i = 1; i < words.size(); ++i) {
      std::string word = StringUtils::toLower(words[i]);
      if (!word.empty()) {
        word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
      }
      out += word;
    }
    return out;
  }

  std::string toPascalCase(const std::string& value) {
    auto words = splitWords(value);
    if (words.empty()) {
      return value;
    }
    std::string out;
    for (auto& word : words) {
      word = StringUtils::toLower(word);
      if (!word.empty()) {
        word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
      }
      out += word;
    }
    return out;
  }

  std::string joinLower(const std::string& value, std::string_view sep) {
    auto words = splitWords(value);
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
      if (i) {
        out += sep;
      }
      out += StringUtils::toLower(words[i]);
    }
    return out;
  }

  std::string findClosestColor(std::string_view compareTo, const std::vector<CompareColorEntry>& colors) {
    if (colors.empty()) {
      return {};
    }
    const Lab target = rgbToLab(Color::fromHex(compareTo));
    std::string closestName;
    double closestDist = std::numeric_limits<double>::infinity();
    for (const auto& entry : colors) {
      try {
        const double dist = labDistance(target, rgbToLab(Color::fromHex(entry.color)));
        if (dist < closestDist) {
          closestDist = dist;
          closestName = entry.name;
        }
      } catch (...) {
      }
    }
    return closestName;
  }

  RichColor applyColorArgFilter(RichColor value, const std::string& name, const std::optional<std::string>& arg) {
    if (!arg) {
      return value;
    }
    std::smatch match;
    if (!std::regex_search(*arg, match, std::regex(R"(["']?(#[0-9a-fA-F]{6})["']?\s*(?:,\s*(.+))?)"))) {
      return value;
    }
    const Color target = Color::fromHex(match[1].str());
    auto [srcHue, srcSat, srcLight] = value.color.toHsl();
    auto [targetHue, _targetSat, _targetLight] = target.toHsl();
    double diff = targetHue - srcHue;
    if (diff > 180.0) {
      diff -= 360.0;
    } else if (diff < -180.0) {
      diff += 360.0;
    }
    double newHue = srcHue;
    if (name == "blend") {
      const std::optional<std::string> amountArg =
          match[2].matched ? std::optional<std::string>(match[2].str()) : std::nullopt;
      const double amount = std::clamp(parseNumber(amountArg), 0.0, 1.0);
      newHue = std::fmod(srcHue + diff * amount + 360.0, 360.0);
    } else if (name == "harmonize") {
      double rotation = std::min(std::fabs(diff) * 0.5, 15.0);
      if (diff < 0.0) {
        rotation = -rotation;
      }
      newHue = std::fmod(srcHue + rotation + 360.0, 360.0);
    }
    value.color = Color::fromHsl(newHue, srcSat, srcLight);
    return value;
  }

  RichColor applyColorFilter(RichColor color, const std::string& name, const std::optional<std::string>& arg) {
    auto [h, s, l] = color.color.toHsl();
    if (name == "grayscale") {
      const int gray =
          static_cast<int>(std::lround(0.299 * color.color.r + 0.587 * color.color.g + 0.114 * color.color.b));
      color.color = Color(gray, gray, gray);
      return color;
    }
    if (name == "invert") {
      color.color = Color(255 - color.color.r, 255 - color.color.g, 255 - color.color.b);
      return color;
    }
    const double numArg = parseNumber(arg);
    if (name == "set_alpha") {
      color.alpha = std::clamp(numArg, 0.0, 1.0);
    } else if (name == "set_lightness") {
      color.color = Color::fromHsl(h, s, std::clamp(numArg / 100.0, 0.0, 1.0));
    } else if (name == "set_hue") {
      color.color = Color::fromHsl(std::fmod(numArg + 360.0, 360.0), s, l);
    } else if (name == "rotate_hue") {
      color.color = Color::fromHsl(std::fmod(h + numArg + 360.0, 360.0), s, l);
    } else if (name == "set_saturation") {
      color.color = Color::fromHsl(h, std::clamp(numArg / 100.0, 0.0, 1.0), l);
    } else if (name == "lighten") {
      color.color = Color::fromHsl(h, s, std::clamp(l + numArg / 100.0, 0.0, 1.0));
    } else if (name == "darken") {
      color.color = Color::fromHsl(h, s, std::clamp(l - numArg / 100.0, 0.0, 1.0));
    } else if (name == "saturate") {
      color.color = Color::fromHsl(h, std::clamp(s + numArg / 100.0, 0.0, 1.0), l);
    } else if (name == "desaturate") {
      color.color = Color::fromHsl(h, std::clamp(s - numArg / 100.0, 0.0, 1.0), l);
    } else if (name == "auto_lightness") {
      const double target = l < 0.5 ? l + numArg / 100.0 : l - numArg / 100.0;
      color.color = Color::fromHsl(h, s, std::clamp(target, 0.0, 1.0));
    } else if (name == "set_red") {
      color.color.r = std::clamp(static_cast<int>(std::lround(numArg)), 0, 255);
    } else if (name == "set_green") {
      color.color.g = std::clamp(static_cast<int>(std::lround(numArg)), 0, 255);
    } else if (name == "set_blue") {
      color.color.b = std::clamp(static_cast<int>(std::lround(numArg)), 0, 255);
    }
    return color;
  }

} // namespace noctalia::theme::filters
