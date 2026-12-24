#include "theme/kde_config.h"

#include "util/string_utils.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <glib.h>
#include <utility>

namespace pollen::desktop::theme {
  std::expected<KdeConfig, std::string> KdeConfig::read(const std::filesystem::path& path, bool required) {
    KdeConfig doc;
    std::error_code ec;
    const auto status = std::filesystem::status(path, ec);
    if (!required && status.type() == std::filesystem::file_type::not_found) {
      return doc;
    }
    if (!std::filesystem::is_regular_file(status)) {
      return std::unexpected("cannot read " + path.string());
    }
    std::ifstream input(path);
    if (!input) {
      return std::unexpected("failed to open " + path.string());
    }

    auto* section = &doc.m_sections.emplace_back();
    std::string line;
    std::size_t lineNumber = 0;
    const auto invalid = [&] {
      return std::unexpected(std::format("invalid or duplicate entry at {}:{}", path.string(), lineNumber));
    };
    while (std::getline(input, line)) {
      ++lineNumber;
      if (!g_utf8_validate(line.data(), static_cast<gssize>(line.size()), nullptr)) {
        return invalid();
      }
      const auto trimmed = StringUtils::trimView(line);
      if (trimmed.empty() || trimmed.front() == '#' || trimmed.front() == ';') {
        section->lines.push_back({.text = std::move(line)});
      } else if (trimmed.front() == '[') {
        if (trimmed.size() < 3 || trimmed.back() != ']') {
          return invalid();
        }
        auto name = StringUtils::trim(trimmed.substr(1, trimmed.size() - 2));
        if (name.empty() || !doc.values.try_emplace(name).second) {
          return invalid();
        }
        section = &doc.m_sections.emplace_back(Section{.name = std::move(name), .header = std::move(line)});
      } else {
        const auto equals = trimmed.find('=');
        if (section->name.empty() || equals == std::string_view::npos) {
          return invalid();
        }
        auto key = StringUtils::trim(trimmed.substr(0, equals));
        const auto value = StringUtils::trimView(trimmed.substr(equals + 1));
        if (key.empty() || !doc.values.at(section->name).try_emplace(key, value).second) {
          return invalid();
        }
        section->lines.push_back({.text = std::move(line), .key = std::move(key)});
      }
    }
    if (!input.eof()) {
      return std::unexpected("failed to read " + path.string());
    }
    return doc;
  }

  std::string KdeConfig::serialize(const Values& updated) const {
    std::string output;
    const auto add = [&](const std::string& key, const std::string& value) {
      output.append(key).append("=").append(value).append("\n");
    };
    for (const auto& section : m_sections) {
      const auto group = updated.find(section.name);
      if (group == updated.end() && !section.name.empty() && std::ranges::none_of(section.lines, [](const Line& line) {
            return line.key.empty();
          })) {
        continue;
      }
      if (!section.header.empty()) {
        output.append(section.header).append("\n");
      }
      for (const auto& line : section.lines) {
        if (line.key.empty()) {
          output.append(line.text).append("\n");
        } else if (group != updated.end()) {
          if (auto key = group->second.find(line.key); key != group->second.end()) {
            if (key->second == values.at(section.name).at(line.key)) {
              output.append(line.text).append("\n");
            } else {
              add(key->first, key->second);
            }
          }
        }
      }
      if (group != updated.end()) {
        for (const auto& [key, value] : group->second) {
          if (!values.at(section.name).contains(key)) {
            add(key, value);
          }
        }
      }
    }
    for (const auto& [name, group] : updated) {
      if (!values.contains(name)) {
        output.append("[").append(name).append("]\n");
        for (const auto& [key, value] : group) {
          add(key, value);
        }
      }
    }
    return output;
  }
} // namespace pollen::desktop::theme
