#pragma once

#include "config/toml.h" // IWYU pragma: keep

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>

class ConfigService;

namespace pollen::desktop::theme {
  struct TemplateInputs {
    std::shared_ptr<const toml::table> config;
    toml::table appearance;
    std::string iconTheme;

    static TemplateInputs capture(const ConfigService& config);
    void resolveCursor();
    bool writeContext(const std::filesystem::path& path, const std::set<std::string>& refresh = {}) const;
    bool changed(std::string_view path, const TemplateInputs& previous) const;
  };

  // Worker-local. Built-ins and user templates share one invocation. Each community bundle has its own.
  class TemplateHistory {
  public:
    using Selection = std::map<std::string, std::set<std::string>>;
    Selection affected(const TemplateInputs& next) const;
    void record(const std::string& source, std::string_view report);
    bool usesCursor() const;
    TemplateInputs previous;

  private:
    using Reads = std::map<std::string, std::set<std::string>>;
    std::map<std::string, Reads> m_reads;
  };
} // namespace pollen::desktop::theme
