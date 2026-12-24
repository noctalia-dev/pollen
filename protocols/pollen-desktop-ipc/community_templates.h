#pragma once

#include "community_palettes.h"

#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::ipc::community {
  inline constexpr std::string_view kTemplateId = "id";
  inline constexpr std::string_view kFirefoxTheme = "firefox-theme";

  struct TemplateSummary {
    std::string id, category;
    bool operator==(const TemplateSummary&) const = default;
  };

  struct TemplateCatalog {
    State state = State::Failed;
    std::vector<TemplateSummary> templates;
    bool operator==(const TemplateCatalog&) const = default;
  };

  struct TemplateEntry {
    std::string id;
    std::vector<std::string> outputs;
    std::string requiresPath, inputPathDynamic, outputPathDynamic;
    std::string preHook, postHook, undoHook;
    // Built-in template this entry applies with, or empty.
    std::string builtinTemplate;
    bool operator==(const TemplateEntry&) const = default;
  };

  struct TemplateReview {
    State state = State::Failed;
    std::string name, unsupported;
    std::vector<TemplateEntry> entries;
    std::vector<std::string> files;
    bool operator==(const TemplateReview&) const = default;
  };
} // namespace pollen::desktop::ipc::community
