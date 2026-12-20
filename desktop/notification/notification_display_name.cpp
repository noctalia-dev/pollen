#include "notification/notification_display_name.h"

#include "net/uri.h"
#include "notification/notification.h"
#include "system/app_identity.h"
#include "system/desktop_entry.h"
#include "system/internal_app_metadata.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

namespace {

  bool looksLikeSite(std::string_view line, bool followedByBlankLine = false) {
    if (uri::isRemoteUrl(line)) {
      line.remove_prefix(line.find("://") + 3);
      if (line.ends_with('/')) {
        line.remove_suffix(1);
      }
    } else if (!followedByBlankLine && line.find('.') == line.rfind('.')) {
      // A single dot without a separator is ambiguous with a filename.
      return false;
    }
    const auto dot = line.rfind('.');
    return dot != std::string_view::npos
        && dot > 0
        && dot + 2 < line.size()
        && !line.starts_with('.')
        && !line.contains("..")
        && std::ranges::all_of(line.substr(dot + 1), [](unsigned char ch) { return std::isalpha(ch); })
        && std::ranges::all_of(line.substr(0, dot), [](unsigned char ch) {
             return std::isalnum(ch) || ch == '-' || ch == '.';
           });
  }

  std::string normalizeDesktopKey(std::string_view key) {
    std::string normalized(key);
    if (normalized.ends_with(".desktop")) {
      normalized.erase(normalized.size() - std::string_view(".desktop").size());
    }
    const auto lastSlash = normalized.find_last_of('/');
    if (lastSlash != std::string::npos) {
      normalized = normalized.substr(lastSlash + 1);
    }
    return normalized;
  }

  std::optional<std::string> nameFromDesktopKey(std::string_view key) {
    if (key.empty()) {
      return std::nullopt;
    }
    const auto entry = findNotificationDesktopEntry(key);
    if (!entry.has_value()) {
      return std::nullopt;
    }
    if (!entry->name.empty()) {
      return entry->name;
    }
    if (!entry->genericName.empty()) {
      return entry->genericName;
    }
    return std::nullopt;
  }

  std::string prettifyIdentifier(std::string value) {
    if (value.empty()) {
      return value;
    }
    for (char& ch : value) {
      if (ch == '-' || ch == '_' || ch == '.') {
        ch = ' ';
      }
    }
    bool capitalize = true;
    for (char& ch : value) {
      if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
        capitalize = true;
        continue;
      }
      if (capitalize) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        capitalize = false;
      }
    }
    return value;
  }

  bool looksLikeTechnicalId(std::string_view name) {
    if (name.empty() || name.contains(' ')) {
      return false;
    }
    if (name.contains('.')) {
      return true;
    }
    bool hasUpper = false;
    bool hasLower = false;
    for (const char ch : name) {
      if (std::isupper(static_cast<unsigned char>(ch)) != 0) {
        hasUpper = true;
      }
      if (std::islower(static_cast<unsigned char>(ch)) != 0) {
        hasLower = true;
      }
    }
    if (!hasUpper && hasLower) {
      return true;
    }
    return name.contains('-') || name.contains('_');
  }

  std::string resolveFromKeys(std::string_view primary, const std::optional<std::string>& desktopEntry) {
    if (desktopEntry.has_value()) {
      if (auto name = nameFromDesktopKey(*desktopEntry)) {
        return *name;
      }
    }
    if (auto name = nameFromDesktopKey(primary)) {
      return *name;
    }
    if (const auto dot = primary.rfind('.'); dot != std::string_view::npos && dot + 1 < primary.size()) {
      if (auto name = nameFromDesktopKey(primary.substr(dot + 1))) {
        return *name;
      }
    }
    if (const auto meta = internal_apps::metadataForAppId(primary); meta.has_value()) {
      return meta->displayName;
    }
    if (looksLikeTechnicalId(primary)) {
      return prettifyIdentifier(std::string(primary));
    }
    return std::string(primary);
  }

} // namespace

NotificationDisplayText notificationDisplayText(const Notification& notification) {
  NotificationDisplayText text{
      .summary = StringUtils::trimLeadingBlankLines(notification.summary),
      .body = StringUtils::trimLeadingBlankLines(notification.body),
  };
  if (text.body.empty()) {
    return text;
  }

  // Browsers can put the site on its own line at either side of the summary/body boundary.
  if (const auto split = text.summary.rfind('\n'); split != std::string::npos) {
    const auto site = StringUtils::trimView(std::string_view(text.summary).substr(split + 1));
    if (looksLikeSite(site)) {
      text.site = site;
      text.summary = StringUtils::trimRightView(std::string_view(text.summary).substr(0, split));
      return text;
    }
  }
  if (const auto split = text.body.find('\n'); split != std::string::npos) {
    const auto site = StringUtils::trimView(std::string_view(text.body).substr(0, split));
    const auto message = std::string_view(text.body).substr(split + 1);
    const bool separated = StringUtils::isBlank(message.substr(0, message.find('\n')));
    if (looksLikeSite(site, separated) && !StringUtils::isBlank(message)) {
      text.site = site;
      text.body = StringUtils::trimLeadingBlankLines(message);
    }
  }
  return text;
}

std::string notificationDisplayAppName(const Notification& notification) {
  if (notification.appName.empty()) {
    return notification.appName;
  }
  return resolveFromKeys(notification.appName, notification.desktopEntry);
}

std::string notificationGroupIcon(const Notification& n) {
  // Only a named app icon is stable. Clients also send avatars as pixels, URLs or temporary files.
  if (n.iconIsAppIcon && n.icon && !n.icon->empty() && n.icon->find_first_of("/:") == std::string::npos) {
    return *n.icon;
  }
  const auto entry = findNotificationDesktopEntry(n.desktopEntry.value_or(n.appName));
  return entry ? entry->icon : std::string{};
}

std::string notificationGroupKey(const Notification& n) {
  auto app = n.desktopEntry ? normalizeDesktopKey(*n.desktopEntry) : std::string{};
  if (app.empty()) {
    app = StringUtils::trim(n.appName);
  }
  if (app.empty()) {
    return "id:" + std::to_string(n.id);
  }

  return StringUtils::toLower(app) + '\0' + notificationGroupIcon(n);
}

std::optional<DesktopEntry> findNotificationDesktopEntry(std::string_view key) {
  if (key.empty()) {
    return std::nullopt;
  }
  return app_identity::findDesktopEntry(normalizeDesktopKey(key), desktopEntries());
}
