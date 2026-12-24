#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace pollen::desktop::theme {
  // KDE uses nested groups such as [Colors:Header][Inactive]. Retain comments, ordering
  // and spelling on entries that a color change does not touch.
  class KdeConfig {
  public:
    using Group = std::map<std::string, std::string>;
    using Values = std::map<std::string, Group>;

    static std::expected<KdeConfig, std::string> read(const std::filesystem::path& path, bool required);
    std::string serialize(const Values& updated) const;

    Values values;

  private:
    struct Line {
      std::string text;
      std::string key;
    };
    struct Section {
      std::string name;
      std::string header;
      std::vector<Line> lines;
    };
    std::vector<Section> m_sections;
  };
} // namespace pollen::desktop::theme
