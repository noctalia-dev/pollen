#pragma once
#include "community_palettes_json.h"
#include "community_templates.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::community {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TemplateSummary, id, category)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TemplateCatalog, state, templates)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
      TemplateEntry, id, outputs, requiresPath, inputPathDynamic, outputPathDynamic, preHook, postHook, undoHook,
      builtinTemplate
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TemplateReview, state, name, unsupported, entries, files)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::community
