#pragma once

#include "dbus/tray/tray_service.h"
#include "icons/status_icon.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace tray {

  inline bool isUniqueBusName(std::string_view value) { return !value.empty() && value.front() == ':'; }

  inline bool isPassiveStatus(const TrayItemInfo& item) { return StringUtils::toLower(item.status) == "passive"; }

  inline bool isTransientUniqueIdentifier(std::string_view value) {
    return isUniqueBusName(value) || value.contains("/:");
  }

  inline std::string lastPathSegment(std::string_view value) {
    if (value.empty()) {
      return {};
    }
    const auto slash = value.find_last_of('/');
    if (slash == std::string_view::npos || slash + 1 >= value.size()) {
      return std::string(value);
    }
    return std::string(value.substr(slash + 1));
  }

  inline void appendIdentifierVariants(std::vector<std::string>& candidates, std::string_view text) {
    if (isTransientUniqueIdentifier(text)) {
      return;
    }
    for (const auto& variant : status_icons::identifierVariants(text)) {
      if (!isTransientUniqueIdentifier(variant)
          && !status_icons::looksGenericStatusItemName(variant)
          && !std::ranges::contains(candidates, variant)) {
        candidates.push_back(variant);
      }
    }
  }

  inline std::vector<std::string> itemIdentifierFields(const TrayItemInfo& item) {
    return {
        item.id,
        item.busName,
        item.itemName,
        item.title,
        item.statusNotifierTitle,
        item.statusNotifierDescription,
        item.objectPath,
        item.iconName,
        item.overlayIconName,
        item.attentionIconName,
        item.processName,
    };
  }

  inline std::vector<std::string> hiddenMatchCandidates(const TrayItemInfo& item) {
    std::vector<std::string> candidates;
    for (const auto& field : itemIdentifierFields(item)) {
      for (const auto& variant : status_icons::identifierVariants(field)) {
        if (!std::ranges::contains(candidates, variant)) {
          candidates.push_back(variant);
        }
      }
    }
    return candidates;
  }

  inline std::vector<std::string> pinMatchCandidates(const TrayItemInfo& item) {
    std::vector<std::string> candidates;
    for (const auto& field : itemIdentifierFields(item)) {
      appendIdentifierVariants(candidates, field);
    }
    return candidates;
  }

  inline bool hiddenTokenMatchesItem(std::string_view token, const TrayItemInfo& item) {
    if (token.empty()) {
      return false;
    }
    const auto normalizedTokens = status_icons::identifierVariants(token);
    const auto candidates = hiddenMatchCandidates(item);
    return std::ranges::any_of(normalizedTokens, [&](const std::string& variant) {
      return std::ranges::contains(candidates, variant);
    });
  }

  inline bool pinnedTokenMatchesItem(std::string_view token, const TrayItemInfo& item) {
    if (status_icons::looksGenericStatusItemName(token) || isTransientUniqueIdentifier(token)) {
      return false;
    }
    const auto normalizedToken = StringUtils::toLower(token);
    const auto candidates = pinMatchCandidates(item);
    return std::ranges::contains(candidates, normalizedToken);
  }

  inline std::string capitalizeFirstLetter(std::string text) {
    if (!text.empty()) {
      text.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(text.front())));
    }
    return text;
  }

  inline std::string normalizedTooltipMatchKey(std::string text) {
    text = StringUtils::toLower(std::move(text));
    std::erase(text, ' ');
    return text;
  }

  // Merge StatusNotifierItem Title with ToolTip title/description for hover text.
  inline std::string formatTrayItemTooltip(const TrayItemInfo& item) {
    std::string tooltipTitle;
    if (!item.statusNotifierDescription.empty()) {
      tooltipTitle = item.statusNotifierDescription;
    } else if (!item.statusNotifierTitle.empty()) {
      tooltipTitle = item.statusNotifierTitle;
    }

    if (tooltipTitle.empty()) {
      return capitalizeFirstLetter(item.title);
    }

    if (item.title.empty()) {
      return tooltipTitle;
    }

    const std::string lowerTitle = StringUtils::toLower(item.title);
    const std::string lowerTooltipTitle = normalizedTooltipMatchKey(tooltipTitle);
    if (lowerTooltipTitle.contains(lowerTitle)) {
      return tooltipTitle;
    }

    return capitalizeFirstLetter(item.title) + " - " + tooltipTitle;
  }

  inline std::string preferredPinToken(const TrayItemInfo& item) {
    // Persist stable human-readable tokens; avoid transient :1.xxx ids and
    // generic Electron/proxy/SNI names shared by unrelated applications.
    if (!status_icons::looksGenericStatusItemName(item.itemName)) {
      return item.itemName;
    }
    if (!status_icons::looksGenericStatusItemName(item.statusNotifierTitle)) {
      return item.statusNotifierTitle;
    }
    if (!status_icons::looksGenericStatusItemName(item.statusNotifierDescription)) {
      return item.statusNotifierDescription;
    }
    if (!status_icons::looksGenericStatusItemName(item.iconName)) {
      return item.iconName;
    }
    if (!status_icons::looksGenericStatusItemName(item.overlayIconName)) {
      return item.overlayIconName;
    }
    if (!status_icons::looksGenericStatusItemName(item.attentionIconName)) {
      return item.attentionIconName;
    }
    if (!status_icons::looksGenericStatusItemName(item.title)) {
      return item.title;
    }
    if (!status_icons::looksGenericStatusItemName(item.processName)) {
      return item.processName;
    }
    if (const auto objectToken = lastPathSegment(item.objectPath);
        !status_icons::looksGenericStatusItemName(objectToken) && !isUniqueBusName(objectToken)) {
      return objectToken;
    }
    if (const auto idToken = lastPathSegment(item.id);
        !status_icons::looksGenericStatusItemName(idToken) && !isUniqueBusName(idToken)) {
      return idToken;
    }
    if (!isTransientUniqueIdentifier(item.busName) && !status_icons::looksGenericStatusItemName(item.busName)) {
      return item.busName;
    }
    return {};
  }

} // namespace tray
