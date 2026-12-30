#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pollen::desktop::ipc::notifications {
  inline constexpr char kFilter[] = "filter";
  inline constexpr char kFilterOrder[] = "filter_order";
  inline constexpr char kEnabled[] = "enabled";
  inline constexpr char kMatch[] = "match";
  inline constexpr char kMatchContent[] = "match_content";
  inline constexpr char kShowToast[] = "show_toast";
  inline constexpr char kSaveHistory[] = "save_history";
  inline constexpr char kPlaySound[] = "play_sound";
  inline constexpr char kBypassDnd[] = "bypass_dnd";
  inline constexpr char kAllowPermanent[] = "allow_permanent";
  inline constexpr char kOverrideDuration[] = "override_duration";
  inline constexpr char kAllowedUrgencies[] = "allowed_urgencies";

  struct Filter {
    std::string name;
    bool enabled = true;
    /// Case-insensitive token matched against app name (exact/substring), desktop entry, or category.
    std::string match;
    /// Optional regular expression matched against the notification summary or body.
    std::string matchContent;
    bool showToast = true;
    bool saveHistory = true;
    bool playSound = true;
    bool bypassDnd = false;
    bool allowPermanent = true;
    std::optional<std::int32_t> overrideDuration;
    /// Empty = allow low, normal, and critical. Otherwise only listed urgencies pass this filter.
    std::vector<std::string> allowedUrgencies;

    auto operator<=>(const Filter&) const = default;
  };

  using Filters = std::vector<Filter>;
} // namespace pollen::desktop::ipc::notifications
