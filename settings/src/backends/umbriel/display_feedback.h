#pragma once

#include "model/model.h"

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::umbriel {
  // Live presentation state is independent of the inventory used to validate a display draft.
  struct DisplayIssue {
    std::string output;
    std::string_view field, messageKey;
    bool affectsPreview(const Model& model, bool alreadyPresent) const;
    bool operator==(const DisplayIssue&) const = default;
  };
  using DisplayFeedback = std::vector<DisplayIssue>;

  DisplayFeedback readDisplayFeedback(std::string_view socket, const nlohmann::json* inventory = nullptr);
  std::string_view displayHint(const DisplayFeedback& feedback, const Model& model, const Setting& field);
} // namespace pollen::umbriel
