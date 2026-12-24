#pragma once

#include "config/toml.h" // IWYU pragma: keep
#include "theme/generator/template/template_engine.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace pollen::desktop::theme {

  // Entry names are local to a manifest. The desktop can render built-ins and a user manifest in one invocation.
  struct TemplateTrace {
    std::string prefix;
    std::optional<std::set<std::string>> refresh;
    std::map<std::string, std::set<std::string>> reads;
  };

  // Parses TOML template configs, applies [config.custom_colors], renders outputs through
  // TemplateEngine, and executes pre/post hooks and post-actions.
  class TemplateConfigRunner {
  public:
    explicit TemplateConfigRunner(TemplateEngine::ThemeData themeData);
    TemplateConfigRunner(
        TemplateEngine::ThemeData themeData, TemplateEngine::Options options, TemplateTrace* trace = nullptr
    );

    bool processConfigFile(const std::filesystem::path& configPath);
    bool processConfigTable(const toml::table& root, const std::filesystem::path& configPath);

    // The two halves of processConfigTable(), for callers that must ingest [config.custom_colors]
    // before rendering templates that are not declared in this config.
    void applyCustomColors(const toml::table& root);
    bool processConfigTemplates(const toml::table& root, const std::filesystem::path& configPath);

  private:
    TemplateEngine::ThemeData m_themeData;
    TemplateEngine::Options m_options;
    TemplateTrace* m_trace;
  };

} // namespace pollen::desktop::theme
