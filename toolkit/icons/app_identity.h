#pragma once

#include "icons/desktop_entry.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace app_identity {

  struct ResolvedRunningApp {
    std::string runningAppId;
    std::string runningLower;
    DesktopEntry entry;
  };

  // Accept desktop file paths and IDs with or without the .desktop suffix.
  std::string_view desktopId(std::string_view key);

  // "my-app_name" -> "My App Name", for an identifier that has to stand in for a name.
  std::string prettifyIdentifier(std::string value);

  // Stream and indicator metadata can supply several possible identifiers.
  // Exact matches across the supplied fields take priority over partial names.
  std::optional<DesktopEntry>
  findByMetadata(std::span<const std::string_view> hints, std::span<const DesktopEntry> entries);

  struct ProgramIconHints {
    std::string_view name;
    std::string_view binary;
    std::string_view appId;
    std::string_view icon;
    bool gameRuntime = false;
  };

  std::vector<std::string> programIconNames(const ProgramIconHints& hints);

  bool matchesLower(
      std::string_view valueLower, std::string_view idLower, std::string_view startupWmClassLower,
      std::string_view nameLower
  );

  bool desktopEntryMatchesLower(const DesktopEntry& entry, std::string_view valueLower);

  // Best-effort lookup by app id, StartupWMClass, and unambiguous application-tail tokens. Operates on
  // the parsed desktop-entry list, which already excludes hidden/NoDisplay/wrong-desktop entries.
  std::optional<DesktopEntry> findDesktopEntry(
      std::string_view appKey, std::span<const DesktopEntry> allEntries,
      std::span<const DesktopEntry> priorityEntries = {}
  );

  // Exact lookup only: desktop-entry id or StartupWMClass (verbatim, or ignoring case and . - _),
  // then display name. Skips the id-tail and shared-token heuristics of findDesktopEntry.
  std::optional<DesktopEntry> findDesktopEntryExact(std::string_view appKey, std::span<const DesktopEntry> allEntries);

  DesktopEntry resolveRunningDesktopEntry(std::string_view runningAppId, std::span<const DesktopEntry> allEntries);

  std::vector<ResolvedRunningApp> resolveRunningApps(
      std::span<const std::string> runningAppIds, std::span<const DesktopEntry> allEntries,
      std::span<const DesktopEntry> priorityEntries = {}
  );

} // namespace app_identity
