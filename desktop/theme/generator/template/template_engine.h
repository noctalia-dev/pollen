#pragma once

#include "config/toml.h" // IWYU pragma: keep

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace pollen::desktop::theme {

  struct GeneratedPalette;

  struct RenderResult {
    std::string text;
    int errorCount = 0;
  };

  struct RenderFileResult {
    bool success = false;
    bool wrote = false;
    int errorCount = 0;
  };

  class HookRunner;

  class TemplateEngine {
  public:
    using ModeMap = std::unordered_map<std::string, std::string>;
    using ThemeData = std::unordered_map<std::string, ModeMap>;

    struct Options {
      std::string defaultMode = "dark";
      std::string imagePath;
      std::string closestColor;
      std::string configDir;
      std::string configFile;
      // Catalog ids of the built-in templates to render; empty renders every entry.
      std::unordered_set<std::string> enabledTemplates;
      // GTK toolkits whose extensions render. Entries extending any other one are skipped.
      std::unordered_set<std::string> gtkExtensions;
      std::function<bool()> cancelRequested;
      std::string schemeType = "content";
      std::string iconTheme;
      std::shared_ptr<const toml::table> appearance;
      std::set<std::string>* reads = nullptr;
      bool verbose = true;
      std::shared_ptr<const toml::table> configTable;
      HookRunner* hookRunner = nullptr;
      std::uint64_t generation = 0;
      // Hard cancel for synchronous user commands: when set true (e.g. at shutdown) an in-flight
      // inline hook or dynamic path command has its process group terminated instead of blocking teardown.
      std::shared_ptr<std::atomic<bool>> hookCancel;
      // Skip post_hook for entries whose outputs were all already up to date.
      bool skipHooksWhenUnchanged = false;
      bool inheritHookProcessGroup = false;
    };

    explicit TemplateEngine(ThemeData themeData);
    TemplateEngine(ThemeData themeData, Options options);

    static ThemeData makeThemeData(const GeneratedPalette& palette);

    RenderResult render(std::string_view templateText);
    RenderFileResult renderFile(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath);

  private:
    ThemeData m_themeData;
    Options m_options;
  };

} // namespace pollen::desktop::theme
