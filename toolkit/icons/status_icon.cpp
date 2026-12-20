#include "icons/status_icon.h"

#include "icons/app_identity.h"
#include "icons/icon_resolver.h"
#include "icons/icon_theme_path_index.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>

namespace status_icons {

  bool looksGenericStatusItemName(std::string_view value) {
    if (value.empty()) {
      return true;
    }
    const auto lower = StringUtils::toLower(value);
    return lower.contains("status_icon")
        || lower.contains("statusnotifieritem")
        || lower.contains("statusnotifier")
        || lower.contains("status-notifier")
        || lower.contains("status notifier")
        || lower == "electron"
        || lower == "xdg-dbus-proxy";
  }

  std::vector<std::string> identifierVariants(std::string_view value) {
    std::vector<std::string> out;
    if (value.empty()) {
      return out;
    }

    auto pushUnique = [&out](std::string candidate) {
      if (candidate.empty()) {
        return;
      }
      if (!std::ranges::contains(out, candidate)) {
        out.push_back(std::move(candidate));
      }
    };

    std::string base(value);
    pushUnique(base);
    pushUnique(StringUtils::toLower(base));

    if (const auto slash = base.find_last_of('/'); slash != std::string::npos && slash + 1 < base.size()) {
      base = base.substr(slash + 1);
      pushUnique(base);
      pushUnique(StringUtils::toLower(base));
    }

    std::string dashed = base;
    std::ranges::replace(dashed, '_', '-');
    pushUnique(dashed);
    pushUnique(StringUtils::toLower(dashed));

    std::string underscored = base;
    std::ranges::replace(underscored, '-', '_');
    pushUnique(underscored);
    pushUnique(StringUtils::toLower(underscored));

    auto pushReducedForms = [&pushUnique](std::string candidate) {
      if (candidate.empty()) {
        return;
      }

      pushUnique(candidate);
      pushUnique(StringUtils::toLower(candidate));

      bool changed = true;
      while (changed && !candidate.empty()) {
        changed = false;

        for (const auto& suffix :
             {"_client", "-client", ".desktop", "_indicator", "-indicator", "_tray", "-tray", "_status", "-status",
              "_panel", "-panel"}) {
          if (candidate.size() > std::char_traits<char>::length(suffix) && candidate.ends_with(suffix)) {
            candidate = candidate.substr(0, candidate.size() - std::char_traits<char>::length(suffix));
            pushUnique(candidate);
            pushUnique(StringUtils::toLower(candidate));
            changed = true;
            break;
          }
        }

        if (changed || candidate.empty()) {
          continue;
        }

        const auto separator = candidate.find_last_of("-_");
        if (separator != std::string::npos && separator + 1 < candidate.size()) {
          const std::string tail = candidate.substr(separator + 1);
          const bool numericTail = std::ranges::all_of(tail, [](unsigned char c) { return std::isdigit(c) != 0; });
          if (numericTail) {
            candidate = candidate.substr(0, separator);
            pushUnique(candidate);
            pushUnique(StringUtils::toLower(candidate));
            changed = true;
            continue;
          }
        }

        for (const auto& suffix : {"-linux", "_linux"}) {
          if (candidate.size() > std::char_traits<char>::length(suffix) && candidate.ends_with(suffix)) {
            candidate = candidate.substr(0, candidate.size() - std::char_traits<char>::length(suffix));
            pushUnique(candidate);
            pushUnique(StringUtils::toLower(candidate));
            changed = true;
            break;
          }
        }
      }
    };

    for (const auto& candidate : std::vector<std::string>{base, dashed, underscored}) {
      pushReducedForms(candidate);
    }

    return out;
  }

} // namespace status_icons

namespace {
  ResolvedIcon statusArtwork(std::string path) {
    const bool symbolic = path.contains("symbolic") || path.contains("/status/");
    return {std::move(path), symbolic};
  }
} // namespace

ResolvedIcon IconResolver::resolveStatusIcon(const StatusIconRequest& request, int logicalSize, int rasterSize) {
  const auto mapped = [&](std::span<const std::string> hints, bool symbolic) -> ResolvedIcon {
    if (hints.empty()) {
      return {};
    }
    const std::vector<std::string_view> keys(hints.begin(), hints.end());
    const auto entry = app_identity::findByMetadata(keys, desktopEntries());
    if (!entry || entry->icon.empty()) {
      return {};
    }
    if (symbolic) {
      auto icon = resolveSymbolicPreferred(entry->icon, rasterSize);
      return icon.symbolic ? icon : ResolvedIcon{};
    }
    return statusArtwork(resolve(entry->icon, rasterSize));
  };

  if (request.type != TrayIconType::Default) {
    auto icon = mapped(request.appHints, request.type == TrayIconType::Symbolic);
    if (!icon.path.empty()) {
      return icon;
    }
  }

  if (auto local = status_icons::ThemePathIconStore::instance().resolve(request.themePath, request.name);
      !local.empty()) {
    return statusArtwork(std::move(local));
  }

  // Stateful names and pixmaps belong to the indicator. A generic app match
  // would hide changes such as online/offline or an attention request.
  const bool named = !status_icons::looksGenericStatusItemName(request.name);
  if (!named && request.hasPixmap) {
    return {};
  }
  const auto variants = named ? status_icons::identifierVariants(request.name) : std::vector<std::string>{};
  const auto names = named ? std::span<const std::string>(variants) : request.appHints;
  if (!named) {
    if (auto icon = mapped(names, false); !icon.path.empty()) {
      return icon;
    }
  }
  for (const auto& name : names) {
    if (status_icons::looksGenericStatusItemName(name) || (name.contains('/') && name != request.name)) {
      continue;
    }
    if (auto vector = resolveStatusVector(name, logicalSize); !vector.empty()) {
      return statusArtwork(std::move(vector));
    }
    if (const auto& path = resolve(name, rasterSize); !path.empty()) {
      return statusArtwork(path);
    }
  }
  return named && !request.hasPixmap ? mapped(names, false) : ResolvedIcon{};
}

std::string IconResolver::resolveStatusOverlay(std::string_view themePath, const std::string& name, int targetSize) {
  if (name.empty()) {
    return {};
  }
  if (auto local = status_icons::ThemePathIconStore::instance().resolve(themePath, name); !local.empty()) {
    return local;
  }
  if (const auto& direct = resolve(name, targetSize); !direct.empty()) {
    return direct;
  }
  return resolveAppOrIconName(name, targetSize);
}
