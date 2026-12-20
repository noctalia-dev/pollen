#include "shell/control_center/tabs/audio_tab.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "pipewire/pipewire_service.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "shell/tooltip/tooltip_manager.h"
#include "system/desktop_entry.h"
#include "system/easyeffects_service.h"
#include "system/icons/icon_resolver.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  constexpr Logger kLogProgramUi{"audio_tab"};
  constexpr auto kVolumeCommitInterval = std::chrono::milliseconds(16);

  // Application icons for AudioTab rows. Must stay function-local: at TU scope
  // its icon-theme walk runs before main(), on every CLI invocation.
  IconResolver& audioTabIconResolver() {
    static IconResolver resolver;
    return resolver;
  }

  bool isGenericAudioLabel(std::string_view value) {
    if (value.empty()) {
      return true;
    }
    std::string normalized;
    normalized.reserve(value.size());
    for (const char ch : value) {
      if (ch == ' ' || ch == '_' || ch == '.') {
        normalized.push_back('-');
      } else {
        normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
      }
    }
    static constexpr std::string_view kBad[] = {"audio-src",   "audio-source", "audio-sink", "audio-output",
                                                "audio-input", "output",       "input",      "stream"};
    return std::ranges::contains(kBad, normalized);
  }

  bool looksLikeRuntimeLauncher(std::string_view value) {
    const std::string normalized = StringUtils::toLower(value);
    if (normalized.empty()) {
      return false;
    }
    static constexpr std::string_view kRuntimeTokens[] = {
        "wine",   "wine64",       "wine64-preloader", "wineserver",
        "proton", "protontricks", "steam-runtime",    "pressure-vessel",
    };
    return std::ranges::any_of(kRuntimeTokens, [&](const auto token) {
      return normalized == token || normalized.contains(token);
    });
  }

  bool looksLikeWaydroidRuntime(std::string_view value) {
    const std::string normalized = StringUtils::toLower(value);
    return normalized == "waydroid"
        || normalized == "waydroid-container"
        || normalized == "org.waydroid.waydroid"
        || normalized.starts_with("waydroid.")
        || normalized.starts_with("org.waydroid.");
  }

  bool isWaydroidProgramStream(const AudioNode& node) {
    return looksLikeWaydroidRuntime(node.applicationBinary)
        || looksLikeWaydroidRuntime(node.applicationId)
        || looksLikeWaydroidRuntime(node.iconName)
        || looksLikeWaydroidRuntime(node.applicationName)
        || looksLikeWaydroidRuntime(node.name);
  }

  bool isLikelyFallbackStreamLabel(std::string_view value) {
    std::string normalized = StringUtils::toLower(value);
    for (char& ch : normalized) {
      if (std::isspace(static_cast<unsigned char>(ch)) != 0 || ch == '_') {
        ch = '-';
      }
    }
    while (normalized.contains("--")) {
      normalized.erase(normalized.find("--"), 1);
    }
    return normalized.starts_with("audio-stream-")
        || normalized.starts_with("stream-")
        || normalized.contains("audio-stream-#");
  }

  bool isLowConfidenceProgramAppName(const AudioNode& node) {
    auto normalizeId = [](std::string value) {
      if (value.ends_with(".desktop")) {
        value.erase(value.size() - std::string_view(".desktop").size());
      }
      const auto lastSlash = value.find_last_of('/');
      if (lastSlash != std::string::npos) {
        value = value.substr(lastSlash + 1);
      }
      StringUtils::toLowerInPlace(value);
      return value;
    };

    if (node.applicationName.empty()) {
      return true;
    }
    if (isGenericAudioLabel(node.applicationName)) {
      return true;
    }

    const std::string appName = normalizeId(node.applicationName);
    const std::string appId = normalizeId(node.applicationId);
    const std::string appBinary = normalizeId(node.applicationBinary);
    const std::string nodeName = normalizeId(node.name);
    const std::string nodeDescription = normalizeId(node.description);
    if (appName.empty()) {
      return true;
    }
    if (!appId.empty() && appName == appId) {
      return false;
    }
    if (!appBinary.empty() && appName == appBinary) {
      return false;
    }
    if (!looksLikeRuntimeLauncher(appName) && (appName == nodeName || appName == nodeDescription)) {
      return false;
    }
    if (looksLikeRuntimeLauncher(appName)) {
      return true;
    }

    auto canonical = [](std::string value) {
      for (char& ch : value) {
        if (ch == '-' || ch == '_' || ch == '.' || std::isspace(static_cast<unsigned char>(ch)) != 0) {
          ch = ' ';
        }
      }
      // collapse spaces
      std::string out;
      out.reserve(value.size());
      bool prevSpace = true;
      for (const char ch : value) {
        const bool isSpace = std::isspace(static_cast<unsigned char>(ch)) != 0;
        if (isSpace) {
          if (!prevSpace) {
            out.push_back(' ');
          }
        } else {
          out.push_back(ch);
        }
        prevSpace = isSpace;
      }
      if (!out.empty() && out.back() == ' ') {
        out.pop_back();
      }
      return out;
    };

    const std::string canonicalName = canonical(appName);
    const std::string canonicalBinary = canonical(appBinary);
    const bool binaryMatchesName = !canonicalBinary.empty()
        && (canonicalName == canonicalBinary
            || canonicalName.contains(canonicalBinary)
            || canonicalBinary.contains(canonicalName));
    // If we have no application.id and the binary disagrees with appName, appName is usually a runtime wrapper label.
    if (appId.empty() && !appBinary.empty() && !binaryMatchesName) {
      return true;
    }

    // Some stream clients expose a runtime/container name in application.name.
    // If application.id is more specific and does not match, prefer the id label.
    const bool idLooksSpecific = appId.contains('.') || appId.contains('-') || appId.contains('_');
    const bool nameLooksSimple =
        !appName.contains('.') && !appName.contains('-') && !appName.contains('_') && !appName.contains(' ');
    return !appId.empty() && appName != appId && idLooksSpecific && nameLooksSimple;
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

  std::string lowerIdentifier(std::string value) {
    if (value.ends_with(".desktop")) {
      value.erase(value.size() - std::string_view(".desktop").size());
    }
    const auto lastSlash = value.find_last_of('/');
    if (lastSlash != std::string::npos) {
      value = value.substr(lastSlash + 1);
    }
    StringUtils::toLowerInPlace(value);
    return value;
  }

  bool isBlankSearchKey(std::string_view s) { return StringUtils::isBlank(s); }

  bool isDesktopTokenDelimiter(unsigned char c) { return c == '-' || c == '_' || c == '.' || std::isspace(c) != 0; }

  // Substring match only when `needle` aligns with token boundaries in `haystack` (hyphen/dot/space/etc.).
  // Prevents "dark hours" matching KDE Ark via "ark" inside "d**ark**", and rejects accidental infixes.
  bool desktopSubstringMatchesWholeTokens(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || haystack.empty() || needle.size() > haystack.size()) {
      return false;
    }
    for (std::size_t pos = 0; pos + needle.size() <= haystack.size();) {
      pos = haystack.find(needle, pos);
      if (pos == std::string_view::npos) {
        return false;
      }
      const bool leftOk = pos == 0 || isDesktopTokenDelimiter(static_cast<unsigned char>(haystack[pos - 1]));
      const std::size_t end = pos + needle.size();
      const bool rightOk = end == haystack.size() || isDesktopTokenDelimiter(static_cast<unsigned char>(haystack[end]));
      if (leftOk && rightOk) {
        return true;
      }
      pos += 1;
    }
    return false;
  }

  bool wholeTokenMatchAtStart(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || haystack.size() < needle.size()) {
      return false;
    }
    if (!haystack.starts_with(needle)) {
      return false;
    }
    const std::size_t end = needle.size();
    return end == haystack.size() || isDesktopTokenDelimiter(static_cast<unsigned char>(haystack[end]));
  }

  bool looksLikeSequelOnlySuffix(std::string_view s) {
    while (!s.empty() && isDesktopTokenDelimiter(static_cast<unsigned char>(s.front()))) {
      s.remove_prefix(1);
    }
    while (!s.empty() && isDesktopTokenDelimiter(static_cast<unsigned char>(s.back()))) {
      s.remove_suffix(1);
    }
    if (s.empty()) {
      return false;
    }
    for (char character : s) {
      if (isDesktopTokenDelimiter(static_cast<unsigned char>(character))) {
        return false;
      }
    }

    std::string tok = StringUtils::toLower(s);

    bool allDigit = true;
    for (char c : tok) {
      if (std::isdigit(static_cast<unsigned char>(c)) == 0) {
        allDigit = false;
        break;
      }
    }
    if (allDigit) {
      return true;
    }

    static constexpr std::string_view kRoman[] = {"ii", "iii", "iv", "vi", "vii", "viii", "ix", "x", "xi", "xii"};
    for (const auto r : kRoman) {
      if (tok == r) {
        return true;
      }
    }

    // Spelled-out sequel ordinals (generic English product naming, not title-specific).
    static constexpr std::string_view kEnglishNumberWords[] = {"two",   "three", "four", "five",   "six",   "seven",
                                                               "eight", "nine",  "ten",  "eleven", "twelve"};
    return std::ranges::contains(kEnglishNumberWords, tok);
  }

  bool crossMatchDesktopSearch(std::string_view lookupKey, std::string_view desktopField) {
    if (lookupKey.empty() || desktopField.empty()) {
      return false;
    }
    if (lookupKey == desktopField) {
      return true;
    }
    const std::string_view shorter = lookupKey.size() <= desktopField.size() ? lookupKey : desktopField;
    const std::string_view longer = lookupKey.size() <= desktopField.size() ? desktopField : lookupKey;
    if (shorter.size() < 2) {
      return false;
    }
    if (!desktopSubstringMatchesWholeTokens(longer, shorter)) {
      return false;
    }
    // Sequel/stream title is longer than base game's .desktop name ("… 2" vs "…"); do not pick the base entry.
    if (lookupKey.size() > desktopField.size() && wholeTokenMatchAtStart(lookupKey, desktopField)) {
      std::string_view remainder = lookupKey.substr(desktopField.size());
      while (!remainder.empty() && isDesktopTokenDelimiter(static_cast<unsigned char>(remainder.front()))) {
        remainder.remove_prefix(1);
      }
      if (looksLikeSequelOnlySuffix(remainder)) {
        return false;
      }
    }
    return true;
  }

  bool isValidDesktopMatch(std::string_view searchTerm, const DesktopEntry& entry) {
    if (searchTerm.empty()) {
      return false;
    }
    const std::string search = lowerIdentifier(std::string(searchTerm));
    if (isBlankSearchKey(search)) {
      return false;
    }
    const std::string id = lowerIdentifier(entry.id);
    const std::string name = lowerIdentifier(entry.name);
    const std::string icon = lowerIdentifier(entry.icon);
    return (!id.empty() && crossMatchDesktopSearch(search, id))
        || (!name.empty() && crossMatchDesktopSearch(search, name))
        || (!icon.empty() && crossMatchDesktopSearch(search, icon));
  }

  void pushUnique(std::vector<std::string>& values, std::string value) {
    if (value.empty()) {
      return;
    }
    if (!std::ranges::contains(values, value)) {
      values.push_back(std::move(value));
    }
  }

  void appendMatchToken(std::vector<std::string>& values, std::string value) {
    value = lowerIdentifier(std::move(value));
    for (char& ch : value) {
      if (ch == ' ' || ch == '_') {
        ch = '-';
      }
    }
    pushUnique(values, value);

    const auto lastDot = value.find_last_of('.');
    if (lastDot != std::string::npos && lastDot + 1 < value.size()) {
      pushUnique(values, value.substr(lastDot + 1));
    }

    static constexpr std::string_view kMprisPrefix = "org.mpris.mediaplayer2.";
    if (value.starts_with(kMprisPrefix)) {
      pushUnique(values, value.substr(kMprisPrefix.size()));
    }

    static constexpr std::string_view kClientSuffix = "-client";
    if (value.ends_with(kClientSuffix) && value.size() > kClientSuffix.size()) {
      pushUnique(values, value.substr(0, value.size() - kClientSuffix.size()));
    }
  }

  std::vector<std::string> streamMatchTokens(const AudioNode& node, std::string_view resolvedAppName) {
    std::vector<std::string> tokens;
    appendMatchToken(tokens, node.applicationId);
    appendMatchToken(tokens, node.applicationBinary);
    appendMatchToken(tokens, node.applicationName);
    appendMatchToken(tokens, node.iconName);
    appendMatchToken(tokens, std::string(resolvedAppName));
    return tokens;
  }

  std::vector<std::string> playerMatchTokens(const MprisPlayerInfo& player) {
    std::vector<std::string> tokens;
    appendMatchToken(tokens, player.desktopEntry);
    appendMatchToken(tokens, player.identity);
    appendMatchToken(tokens, player.busName);
    return tokens;
  }

  std::string_view reverseDnsAppSegment(std::string_view id) {
    const auto lastDot = id.rfind('.');
    if (lastDot == std::string_view::npos || lastDot + 1 >= id.size()) {
      return {};
    }
    return id.substr(lastDot + 1);
  }

  const DesktopEntry* findDesktopEntryByTerm(std::string_view term) {
    return AudioTab::matchDesktopEntryByTerm(term, desktopEntries());
  }

  struct DesktopEntryMatch {
    const DesktopEntry* entry = nullptr;
    const char* matchedVia = nullptr;
    std::string normalizedTerm;
  };

  DesktopEntryMatch lookupDesktopEntryForProgramStream(const AudioNode& node, std::string_view resolvedBeforeDesktop) {
    DesktopEntryMatch out;
    const bool waydroidStream = isWaydroidProgramStream(node);
    const std::string binary = lowerIdentifier(StringUtils::trim(node.applicationBinary));
    // Wine/Proton streams report wine64-preloader etc.; matching desktop entries by that binary (or
    // the shared Icon=wine) incorrectly picks unrelated apps (e.g. Protontricks) before app/node name.
    if (!binary.empty() && !looksLikeRuntimeLauncher(node.applicationBinary)) {
      if (const DesktopEntry* entry = findDesktopEntryByTerm(binary)) {
        out.entry = entry;
        out.matchedVia = "binary";
        out.normalizedTerm = binary;
        return out;
      }
    }
    const std::string appId = lowerIdentifier(StringUtils::trim(node.applicationId));
    if (!appId.empty()) {
      if (const DesktopEntry* entry = findDesktopEntryByTerm(appId)) {
        out.entry = entry;
        out.matchedVia = "application_id";
        out.normalizedTerm = appId;
        return out;
      }
    }
    const std::string appName = lowerIdentifier(StringUtils::trim(node.applicationName));
    if (!waydroidStream && !appName.empty() && !isGenericAudioLabel(appName) && !looksLikeRuntimeLauncher(appName)) {
      if (const DesktopEntry* entry = findDesktopEntryByTerm(appName)) {
        out.entry = entry;
        out.matchedVia = "application_name";
        out.normalizedTerm = appName;
        return out;
      }
    }
    const std::string resolved = lowerIdentifier(StringUtils::trim(resolvedBeforeDesktop));
    if (!waydroidStream && !resolved.empty() && !isGenericAudioLabel(resolved) && !looksLikeRuntimeLauncher(resolved)) {
      if (const DesktopEntry* entry = findDesktopEntryByTerm(resolved)) {
        out.entry = entry;
        out.matchedVia = "resolved_intermediate";
        out.normalizedTerm = resolved;
        return out;
      }
    }
    const std::string nodeName = lowerIdentifier(StringUtils::trim(node.name));
    if (!waydroidStream && !nodeName.empty()) {
      if (const DesktopEntry* entry = findDesktopEntryByTerm(nodeName)) {
        out.entry = entry;
        out.matchedVia = "node_name";
        out.normalizedTerm = nodeName;
        return out;
      }
    }
    return out;
  }

  const DesktopEntry* findDesktopEntryForNode(const AudioNode& node, std::string_view resolvedAppName) {
    return lookupDesktopEntryForProgramStream(node, resolvedAppName).entry;
  }

  struct ResolveProgramNameResult {
    std::string displayName;
    DesktopEntryMatch desktop;
  };

  ResolveProgramNameResult resolveProgramDisplayName(const AudioNode& node, const MprisPlayerInfo* player) {
    ResolveProgramNameResult result;
    std::string resolved = node.applicationName;
    const bool appNameIsGeneric = isLowConfidenceProgramAppName(node);

    if (appNameIsGeneric) {
      // Force fallback chain when app name is considered low-confidence.
      resolved.clear();
    }
    if (resolved.empty()) {
      if (!node.applicationId.empty() && !isGenericAudioLabel(node.applicationId)) {
        resolved = prettifyIdentifier(node.applicationId);
      }
    }
    if (resolved.empty() || isGenericAudioLabel(resolved)) {
      if (!node.applicationBinary.empty() && !isGenericAudioLabel(node.applicationBinary)) {
        resolved = prettifyIdentifier(node.applicationBinary);
      }
    }
    if ((resolved.empty() || isGenericAudioLabel(resolved) || looksLikeRuntimeLauncher(resolved))
        && !node.streamTitle.empty()
        && !isGenericAudioLabel(node.streamTitle)
        && !looksLikeRuntimeLauncher(node.streamTitle)
        && !isLikelyFallbackStreamLabel(node.streamTitle)) {
      resolved = node.streamTitle;
    }
    if ((resolved.empty()
         || isGenericAudioLabel(resolved)
         || looksLikeRuntimeLauncher(resolved)
         || (lowerIdentifier(resolved) == lowerIdentifier(node.name)
             && lowerIdentifier(resolved) == lowerIdentifier(node.description)
             && node.applicationId.empty()
             && node.applicationBinary.empty()))
        && player != nullptr
        && !player->identity.empty()
        && !isGenericAudioLabel(player->identity)) {
      resolved = player->identity;
    }
    result.desktop = lookupDesktopEntryForProgramStream(node, resolved);
    if (result.desktop.entry != nullptr
        && !result.desktop.entry->name.empty()
        && !isGenericAudioLabel(result.desktop.entry->name)) {
      resolved = result.desktop.entry->name;
    }
    if (resolved.empty() || isGenericAudioLabel(resolved) || looksLikeRuntimeLauncher(resolved)) {
      resolved = !node.name.empty() ? node.name : node.description;
    }
    if (isGenericAudioLabel(resolved) && !node.iconName.empty()) {
      resolved = prettifyIdentifier(node.iconName);
    }
    if ((resolved.empty() || isGenericAudioLabel(resolved)) && player != nullptr && !player->identity.empty()) {
      resolved = player->identity;
    }
    if (resolved.empty()) {
      resolved = "Application";
    }
    result.displayName = std::move(resolved);
    return result;
  }

  void logDesktopEntryMatchIfChanged(std::string& lastKey, std::uint32_t nodeId, const DesktopEntryMatch& desk) {
    if (desk.entry == nullptr || desk.matchedVia == nullptr) {
      return;
    }
    const std::string nextKey =
        std::to_string(nodeId) + "|" + desk.matchedVia + "|" + desk.normalizedTerm + "|" + desk.entry->id;
    if (nextKey == lastKey) {
      return;
    }
    lastKey = nextKey;
    kLogProgramUi.debug(
        "program stream desktop entry: pw.nodeId={} matched_via={} normalized_term='{}' entry.id='{}' "
        "entry.name='{}' entry.path='{}'",
        nodeId, desk.matchedVia, desk.normalizedTerm, desk.entry->id, desk.entry->name, desk.entry->path
    );
  }

  bool tokenListsMatch(const std::vector<std::string>& left, const std::vector<std::string>& right) {
    for (const auto& a : left) {
      if (a.empty() || isGenericAudioLabel(a)) {
        continue;
      }
      for (const auto& b : right) {
        if (b.empty() || isGenericAudioLabel(b)) {
          continue;
        }
        if (a == b) {
          return true;
        }
      }
    }
    return false;
  }

  std::string nowPlayingLabel(const MprisPlayerInfo* player) {
    if (player == nullptr || player->title.empty()) {
      return {};
    }
    const std::string artists = joinedArtists(player->artists);
    return artists.empty() ? player->title : artists + " - " + player->title;
  }

  std::string
  programResolutionIdentityKey(const AudioNode& node, const MprisPlayerInfo* player, std::string_view resolvedAppName) {
    std::string key;
    key.reserve(512);
    key = std::to_string(node.id);
    auto appendField = [&key](std::string_view field) {
      key.push_back('|');
      key.append(field);
    };
    appendField(node.applicationName);
    appendField(node.applicationId);
    appendField(node.applicationBinary);
    appendField(node.iconName);
    appendField(node.name);
    appendField(node.description);
    if (player != nullptr) {
      appendField(player->identity);
      appendField(player->busName);
      appendField(player->desktopEntry);
    }
    appendField(resolvedAppName);
    return key;
  }

  std::string formatTokenPreview(const std::vector<std::string>& tokens, std::size_t maxTokens) {
    std::string out;
    std::size_t shown = 0;
    for (const auto& t : tokens) {
      if (t.empty() || isGenericAudioLabel(t)) {
        continue;
      }
      if (shown >= maxTokens) {
        out += ", ...";
        break;
      }
      if (!out.empty()) {
        out += ", ";
      }
      out += t;
      ++shown;
    }
    return out;
  }

  void logProgramVolumeResolutionIfChanged(
      std::string& lastKey, const AudioNode& node, const MprisPlayerInfo* player, std::string_view resolvedAppName,
      std::size_t mprisPlayerCount
  ) {
    const std::string nextKey = programResolutionIdentityKey(node, player, resolvedAppName);
    if (nextKey == lastKey) {
      return;
    }
    lastKey = nextKey;
    const std::vector<std::string> streamTokens = streamMatchTokens(node, node.applicationName);
    const std::string tokenPreview = formatTokenPreview(streamTokens, 12);
    if (player != nullptr) {
      kLogProgramUi.debug(
          "application volume: id={} pw[app.name='{}' app.id='{}' binary='{}' icon='{}' node.name='{}' desc='{}'] "
          "mpris[match identity='{}' bus='{}' desktop='{}' status='{}'] resolved='{}' streamTokens=[{}] "
          "mprisPlayerCount={}",
          node.id, node.applicationName, node.applicationId, node.applicationBinary, node.iconName, node.name,
          node.description, player->identity, player->busName, player->desktopEntry, player->playbackStatus,
          resolvedAppName, tokenPreview, mprisPlayerCount
      );
    } else {
      kLogProgramUi.debug(
          "application volume: id={} pw[app.name='{}' app.id='{}' binary='{}' icon='{}' node.name='{}' desc='{}'] "
          "mpris[no match] resolved='{}' streamTokens=[{}] mprisPlayerCount={}",
          node.id, node.applicationName, node.applicationId, node.applicationBinary, node.iconName, node.name,
          node.description, resolvedAppName, tokenPreview, mprisPlayerCount
      );
    }
  }

  const MprisPlayerInfo* findMatchingPlayer(
      const std::vector<MprisPlayerInfo>& players, const AudioNode& node, std::string_view resolvedAppName
  ) {
    const std::vector<std::string> streamTokens = streamMatchTokens(node, resolvedAppName);
    const MprisPlayerInfo* fallback = nullptr;
    for (const auto& player : players) {
      if (!tokenListsMatch(streamTokens, playerMatchTokens(player))) {
        continue;
      }
      if (player.playbackStatus == "Playing") {
        return &player;
      }
      if (fallback == nullptr) {
        fallback = &player;
      }
    }
    return fallback;
  }

  std::vector<MprisPlayerInfo> allMprisPlayers(const MprisService* mpris) {
    if (mpris == nullptr) {
      return {};
    }
    return mpris->listPlayers();
  }

  void appendDesktopIconCandidates(
      std::vector<std::string>& candidates, const AudioNode& node, std::string_view resolvedAppName
  ) {
    if (const DesktopEntry* entry = findDesktopEntryForNode(node, resolvedAppName);
        entry != nullptr && !entry->icon.empty()) {
      pushUnique(candidates, entry->icon);
      pushUnique(candidates, entry->id);
    }
  }

  void appendFallbackIconCandidates(std::vector<std::string>& candidates, const AudioNode& node) {
    if (looksLikeRuntimeLauncher(node.applicationName)
        || looksLikeRuntimeLauncher(node.applicationBinary)
        || looksLikeRuntimeLauncher(node.applicationId)
        || isLikelyFallbackStreamLabel(node.streamTitle)) {
      for (const std::string icon :
           {"wine", "steam", "applications-games", "application-x-executable", "application-default-icon"}) {
        pushUnique(candidates, icon);
      }
    }
  }

  // Hide devices whose active route is unavailable (e.g. an HDMI port with nothing plugged in), but
  // always keep the current default so the active selection is never hidden.
  std::vector<AudioNode> availableDevices(std::span<const AudioNode> devices, std::uint32_t defaultId) {
    std::vector<AudioNode> out;
    out.reserve(devices.size());
    for (const auto& device : devices) {
      if (device.available || device.id == defaultId) {
        out.push_back(device);
      }
    }
    return out;
  }

  std::vector<std::string_view> deviceLabelTokens(std::string_view label) {
    std::vector<std::string_view> tokens;
    std::size_t pos = 0;
    while (pos < label.size()) {
      while (pos < label.size() && label[pos] == ' ') {
        ++pos;
      }
      const std::size_t start = pos;
      while (pos < label.size() && label[pos] != ' ') {
        ++pos;
      }
      if (pos > start) {
        tokens.push_back(label.substr(start, pos - start));
      }
    }
    return tokens;
  }

  std::size_t commonTokenCount(std::span<const std::string_view> a, std::span<const std::string_view> b) {
    const std::size_t limit = std::min(a.size(), b.size());
    std::size_t count = 0;
    while (count < limit && a[count] == b[count]) {
      ++count;
    }
    return count;
  }

  std::string joinTokens(std::span<const std::string_view> tokens) {
    std::string out;
    for (const std::string_view token : tokens) {
      if (!out.empty()) {
        out.push_back(' ');
      }
      out.append(token);
    }
    return out;
  }

  struct DeviceMenuItem {
    std::uint32_t id = 0;
    std::string label;
    bool selected = false;
  };

  // PipeWire sink/source descriptions are "card + profile/port" concatenations, so a multi-port card
  // yields several near-identical labels. Fold labels sharing a substantial token prefix under one
  // non-interactive header so each entry carries only its distinguishing tail.
  std::vector<ContextMenuControlEntry> buildDeviceMenuEntries(std::vector<DeviceMenuItem> items) {
    constexpr std::size_t kMinSharedTokens = 2;

    std::ranges::sort(items, [](const DeviceMenuItem& a, const DeviceMenuItem& b) {
      return std::tie(a.label, a.id) < std::tie(b.label, b.id);
    });

    std::vector<std::vector<std::string_view>> tokens;
    tokens.reserve(items.size());
    for (const DeviceMenuItem& item : items) {
      tokens.push_back(deviceLabelTokens(item.label));
    }

    auto deviceEntry = [](const DeviceMenuItem& item, std::string label, std::uint8_t indentLevel = 0) {
      return ContextMenuControlEntry{
          .id = static_cast<std::int32_t>(item.id),
          .label = std::move(label),
          .checkmark = true,
          .toggleState = item.selected ? 1 : 0,
          .indentLevel = indentLevel,
          .ellipsize = TextEllipsize::Middle,
      };
    };

    std::vector<ContextMenuControlEntry> entries;
    entries.reserve(items.size());
    std::size_t i = 0;
    while (i < items.size()) {
      // Grow the run while the shared token prefix stays substantial.
      std::size_t shared = tokens[i].size();
      std::size_t j = i + 1;
      while (j < items.size()) {
        const std::size_t common = commonTokenCount(std::span(tokens[i]).first(shared), tokens[j]);
        if (common < kMinSharedTokens) {
          break;
        }
        shared = common;
        ++j;
      }
      // A member whose whole label is the shared prefix would fold to an empty entry; keep such
      // runs unfolded (the first item is emitted alone and grouping restarts at the next one).
      bool foldable = j - i >= 2;
      for (std::size_t k = i; foldable && k < j; ++k) {
        foldable = tokens[k].size() > shared;
      }
      if (foldable) {
        entries.push_back({
            .label = joinTokens(std::span(tokens[i]).first(shared)),
            .header = true,
            .ellipsize = TextEllipsize::Middle,
        });
        for (std::size_t k = i; k < j; ++k) {
          entries.push_back(deviceEntry(items[k], joinTokens(std::span(tokens[k]).subspan(shared)), 1));
        }
        if (j < items.size()) {
          entries.push_back({.separator = true});
        }
        i = j;
      } else {
        entries.push_back(deviceEntry(items[i], items[i].label));
        ++i;
      }
    }
    return entries;
  }

  void showAudioMenu(
      ContextMenuPopup& popup, Node& anchor, float scale, float minWidth, std::vector<ContextMenuControlEntry> entries,
      std::function<void(std::uint32_t)> activate
  ) {
    auto& panels = PanelManager::instance();
    const auto parent = panels.fallbackPopupParentContext();
    if (!parent || entries.empty()) {
      return;
    }

    float x = 0.0F;
    float y = 0.0F;
    Node::absolutePosition(&anchor, x, y);
    TooltipManager::instance().forceDestroy();
    panels.configureContextMenuPopup(popup);
    popup.setOnActivate([activate = std::move(activate)](const ContextMenuControlEntry& entry) {
      activate(static_cast<std::uint32_t>(std::max<std::int32_t>(0, entry.id)));
    });
    popup.setOnDismissed([surface = parent->surface] {
      // The panel manager may already be gone when the popup is destroyed at shutdown.
      if (auto* manager = PanelManager::current()) {
        manager->clearActivePopup();
        manager->endAttachedPopup(surface);
      }
    });
    popup.open({
        .entries = std::move(entries),
        .minMenuWidth = minWidth,
        .maxMenuWidth = 420 * scale,
        .contentScale = scale,
        .maxVisible = 10,
        .anchor =
            {.x = static_cast<std::int32_t>(x),
             .y = static_cast<std::int32_t>(y),
             .width = static_cast<std::int32_t>(anchor.width()),
             .height = static_cast<std::int32_t>(anchor.height())},
        .parent = {.attach = parent->attach, .output = parent->output},
        .pointerParentSurface = parent->surface,
    });
    if (popup.isOpen()) {
      panels.beginAttachedPopup(parent->surface);
      panels.setActivePopup(&popup);
    }
  }

  constexpr float kIdentityGrow = 0.85F;

  std::unique_ptr<Label> mixerPercent(float scale, Label** out) {
    return ui::label(
        {.out = out,
         .text = "—",
         .fontSize = 14 * scale,
         .fontWeight = FontWeight::Medium,
         .minWidth = 46 * scale,
         .maxLines = 1,
         .textAlign = TextAlign::End}
    );
  }

  class ProgramVolumeRow : public Flex {
  public:
    void setIconColorization(std::optional<ColorSpec> tint) { m_icon->setAppIconColorization(tint); }

    ProgramVolumeRow(
        PipeWireService* audio, std::uint32_t id, float sliderMax, float scale,
        std::function<void(float)> onQueueVolume, std::function<void()> onCommitVolume
    )
        : m_audio(audio), m_id(id), m_onQueueVolume(std::move(onQueueVolume)),
          m_onCommitVolume(std::move(onCommitVolume)) {
      setDirection(FlexDirection::Horizontal);
      setAlign(FlexAlign::Center);
      setGap(10 * scale);
      setMinHeight(46 * scale);
      m_iconSize = 24 * scale;

      addChild(iconButton(
          scale, "volume",
          [this] {
            if (m_audio) {
              m_audio->setProgramOutputMuted(m_id, !m_muted);
              PanelManager::instance().refresh();
            }
          },
          &m_muteButton
      ));

      auto identity = ui::row({.align = FlexAlign::Center, .gap = scale * 8, .flexGrow = kIdentityGrow});
      identity->addChild(
          ui::image({
              .out = &m_icon,
              .fit = ImageFit::Contain,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .width = m_iconSize,
              .height = m_iconSize,
              .visible = false,
              .configure = [this](Image& image) {
                image.setAsyncReadyCallback([this] {
                  if (m_icon->loadState() == ImageLoadState::Failed) {
                    m_icon->setVisible(false);
                    m_lastIconPath.clear();
                  }
                  PanelManager::instance().requestLayout();
                });
              },
          })
      );
      identity->addChild(
          ui::column(
              {.align = FlexAlign::Stretch, .gap = 3 * scale, .flexGrow = 1.0F},
              ui::label(
                  {.out = &m_appNameLabel, .fontSize = scale * 15, .fontWeight = FontWeight::SemiBold, .maxLines = 1}
              ),
              ui::label(
                  {.out = &m_subtitleLabel,
                   .fontSize = scale * 13,
                   .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                   .maxLines = 1,
                   .visible = false}
              )
          )
      );
      auto route = iconButton(
          scale, "headphones",
          [this] {
            if (m_onRoutingMenuRequested) {
              m_onRoutingMenuRequested(m_routingButton);
            }
          },
          &m_routingButton
      );
      route->setTooltip(i18n::tr("control-center.audio.route"));
      identity->addChild(std::move(route));
      addChild(std::move(identity));

      addChild(volumeSlider(
          scale, &m_slider, sliderMax,
          [this](double value) {
            if (m_syncing || !m_audio) {
              return;
            }
            m_valueLabel->setText(std::format("{:.0f}%", value * 100));
            m_onQueueVolume(static_cast<float>(value));
          },
          [this] { m_onCommitVolume(); }
      ));
      addChild(mixerPercent(scale, &m_valueLabel));
    }

    void doLayout(Renderer& renderer) override {
      if (m_icon != nullptr) {
        // Load icons lazily during layout.
        const bool iconIdentityChanged = m_lastLoadedIconIdentity != m_iconIdentityKey;
        if (iconIdentityChanged && !m_iconIdentityKey.empty() && !m_iconCandidates.empty()) {
          bool shown = false;
          const int targetPx = static_cast<int>(std::round(m_iconSize));
          for (const std::string& candidate : m_iconCandidates) {
            const auto& resolved = audioTabIconResolver().resolve(candidate, targetPx);
            if (!resolved.empty()) {
              if (resolved != m_lastIconPath) {
                m_icon->setSourceFile(renderer, resolved, {.targetSize = targetPx, .mipmap = true});
                m_lastIconPath = resolved;
              }
              // Shown while loading so the slot does not pop in; the ready callback hides it if the decode fails.
              shown = m_icon->loadState() != ImageLoadState::Failed;
              break;
            }
          }
          m_icon->setVisible(shown);
          if (!shown) {
            m_lastIconPath.clear();
          }
          m_lastLoadedIconIdentity = m_iconIdentityKey;
        }
      }

      Flex::doLayout(renderer);
    }

    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      return measureByLayout(renderer, constraints);
    }

    void doArrange(Renderer& renderer, const LayoutRect& rect) override { arrangeByLayout(renderer, rect); }

    void setRoutingMenuRequestedCallback(std::function<void(Node*)> callback) {
      m_onRoutingMenuRequested = std::move(callback);
    }

    void
    syncFromNode(const AudioNode& node, const MprisPlayerInfo* player, float sliderMax, std::size_t mprisPlayerCount) {
      const bool isSink = node.mediaClass == "Audio/Sink";
      const ResolveProgramNameResult resolved = isSink ? ResolveProgramNameResult{.displayName = audioDeviceLabel(node)}
                                                       : resolveProgramDisplayName(node, player);
      const std::string& resolvedAppName = resolved.displayName;
      logDesktopEntryMatchIfChanged(m_desktopMatchLogKey, node.id, resolved.desktop);
      logProgramVolumeResolutionIfChanged(m_programResolutionLogKey, node, player, resolvedAppName, mprisPlayerCount);

      std::string title = node.streamTitle;
      if (title.empty() && !node.name.empty() && node.name != resolvedAppName) {
        title = node.name;
      }
      if (title == resolvedAppName || isGenericAudioLabel(title) || isLikelyFallbackStreamLabel(title)) {
        title.clear();
      }
      if (title.empty()) {
        title = nowPlayingLabel(player);
      }

      m_appNameLabel->setText(resolvedAppName);
      const bool showSubtitle = !isSink && !title.empty() && title != resolvedAppName;
      if (m_subtitleLabel->visible() != showSubtitle) {
        m_subtitleLabel->setVisible(showSubtitle);
      }
      if (showSubtitle) {
        if (m_subtitleLabel->text() != title) {
          m_subtitleLabel->setText(title);
        }
      } else if (!m_subtitleLabel->text().empty()) {
        m_subtitleLabel->setText("");
      }

      const float displayedVolume = std::max(0.0F, node.volume);
      m_muted = node.muted;
      m_muteButton->setGlyph(m_muted ? "volume-off" : "volume");
      m_slider->setOpacity(m_muted ? 0.45F : 1.0F);
      m_routingButton->setVisible(!isSink);
      m_routingButton->setSelected(node.routePinned);
      if (!m_slider->dragging()) {
        m_syncing = true;
        m_slider->setRange(0.0F, sliderMax);
        m_slider->setValue(std::min(displayedVolume, sliderMax));
        m_syncing = false;
        m_valueLabel->setText(std::format("{:.0f}%", displayedVolume * 100));
      }

      std::vector<std::string> candidates;
      auto sanitize = [](std::string s) {
        const auto lastSlash = s.find_last_of('/');
        if (lastSlash != std::string::npos) {
          s = s.substr(lastSlash + 1);
        }
        if (s.ends_with(".desktop")) {
          s.erase(s.size() - std::string_view(".desktop").size());
        }

        for (std::string_view sep : {" - "}) {
          const auto pos = s.find(sep);
          if (pos != std::string::npos) {
            s = s.substr(0, pos);
            break;
          }
        }

        StringUtils::toLowerInPlace(s);
        for (char& c : s) {
          if (c == ' ' || c == '_') {
            c = '-';
          }
        }
        return s;
      };

      const std::string candidateIcon = sanitize(node.iconName);
      const std::string candidateId = sanitize(node.applicationId);
      const std::string candidateApp = sanitize(resolvedAppName);
      const std::string candidateFallback =
          sanitize(node.applicationBinary.empty() ? node.name : node.applicationBinary);
      if (!candidateApp.empty()) {
        pushUnique(candidates, candidateApp);
        pushUnique(candidates, candidateApp + ".desktop");
      }
      if (!candidateFallback.empty() && candidateFallback != candidateApp) {
        pushUnique(candidates, candidateFallback);
        pushUnique(candidates, candidateFallback + ".desktop");
      }
      if (!candidateId.empty() && candidateId != candidateApp && candidateId != candidateFallback) {
        pushUnique(candidates, candidateId);
        pushUnique(candidates, candidateId + ".desktop");
      }
      appendDesktopIconCandidates(candidates, node, resolvedAppName);
      appendFallbackIconCandidates(candidates, node);
      // Keep raw node icon as final fallback (Electron streams often report Chromium icon names).
      if (!candidateIcon.empty()) {
        pushUnique(candidates, candidateIcon);
        pushUnique(candidates, candidateIcon + ".desktop");
      }
      std::string nextIconIdentity;
      nextIconIdentity.reserve(128);
      for (const auto& candidate : candidates) {
        nextIconIdentity += candidate;
        nextIconIdentity.push_back('|');
      }
      if (nextIconIdentity != m_iconIdentityKey) {
        m_iconIdentityKey = std::move(nextIconIdentity);
        m_iconCandidates = std::move(candidates);
        m_lastLoadedIconIdentity.clear();
        m_lastIconPath.clear();
      }
    }

    std::uint32_t id() const noexcept { return m_id; }
    bool dragging() const noexcept { return m_slider != nullptr && m_slider->dragging(); }

  private:
    PipeWireService* m_audio = nullptr;
    std::uint32_t m_id = 0;

    Image* m_icon = nullptr;
    float m_iconSize = 0.0F;
    Label* m_appNameLabel = nullptr;
    Label* m_subtitleLabel = nullptr;

    std::string m_iconIdentityKey;
    std::string m_lastLoadedIconIdentity;
    std::string m_lastIconPath;
    std::vector<std::string> m_iconCandidates;
    std::string m_programResolutionLogKey;
    std::string m_desktopMatchLogKey;

    Slider* m_slider = nullptr;
    Label* m_valueLabel = nullptr;
    Button* m_muteButton = nullptr;
    Button* m_routingButton = nullptr;

    bool m_syncing = false;
    bool m_muted = false;

    std::function<void(float)> m_onQueueVolume;
    std::function<void()> m_onCommitVolume;
    std::function<void(Node*)> m_onRoutingMenuRequested;
  };

  std::vector<AudioNode> sortedDevices(const std::vector<AudioNode>& devices) {
    std::vector<AudioNode> sorted = devices;
    std::ranges::sort(sorted, [](const AudioNode& a, const AudioNode& b) {
      const std::string& left = !a.description.empty() ? a.description : a.name;
      const std::string& right = !b.description.empty() ? b.description : b.name;
      if (left != right) {
        return left < right;
      }
      return a.id < b.id;
    });
    return sorted;
  }

} // namespace

AudioTab::AudioTab(
    PipeWireService* audio, EasyEffectsService* easyEffects, MprisService* mpris, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_audio(audio), m_easyEffects(easyEffects), m_mpris(mpris), m_config(config), m_wayland(wayland),
      m_renderContext(renderContext) {
  m_appIconColorizeConn =
      shellAppIconColorizationChanged().connect([] { PanelManager::instance().requestUpdateOnly(); });
}

AudioTab::~AudioTab() = default;

void AudioTab::openDeviceMenu(DeviceVolumeRowState& row, const DeviceMenuModel& menu) {
  if (m_deviceMenuPopup == nullptr || m_audio == nullptr || !menu.devices || !menu.defaultDeviceId || !menu.activate) {
    return;
  }

  const AudioState& state = m_audio->state();

  const std::uint32_t defaultDeviceId = menu.defaultDeviceId(state);
  auto items = availableDevices(menu.devices(state), defaultDeviceId)
      | std::views::transform([&](const AudioNode& node) {
                 return DeviceMenuItem{
                     .id = node.id,
                     .label = audioDeviceLabel(node),
                     .selected = node.id == defaultDeviceId,
                 };
               })
      | std::ranges::to<std::vector>();
  const float scale = contentScale();
  showAudioMenu(
      *m_deviceMenuPopup, *row.menuButton, scale, std::min(280 * scale, row.menuButton->width()),
      buildDeviceMenuEntries(std::move(items)), menu.activate
  );
}

void AudioTab::openProgramRoutingMenu(Node* anchor, std::uint32_t programStreamId) {
  if (m_deviceMenuPopup == nullptr || m_audio == nullptr || anchor == nullptr) {
    return;
  }

  const AudioState& state = m_audio->state();
  const auto stream = std::ranges::find(state.programOutputs, programStreamId, &AudioNode::id);
  if (stream == state.programOutputs.end()) {
    return;
  }

  auto items = availableDevices(state.sinks, state.defaultSinkId)
      | std::views::transform([&](const AudioNode& sink) {
                 return DeviceMenuItem{
                     .id = sink.id,
                     .label = audioDeviceLabel(sink),
                     .selected = stream->routePinned && sink.id == stream->routeSinkId,
                 };
               })
      | std::ranges::to<std::vector>();

  // Entry id 0 clears the route: the stream follows the default sink again.
  std::vector<ContextMenuControlEntry> entries{
      ContextMenuControlEntry{
          .id = 0,
          .label = i18n::tr("control-center.audio.default-device"),
          .checkmark = true,
          .toggleState = stream->routePinned ? 0 : 1,
      },
      ContextMenuControlEntry{.separator = true},
  };
  std::ranges::move(buildDeviceMenuEntries(std::move(items)), std::back_inserter(entries));

  showAudioMenu(
      *m_deviceMenuPopup, *anchor, contentScale(), 240 * contentScale(), std::move(entries),
      [this, programStreamId](std::uint32_t id) { m_audio->moveProgramOutput(programStreamId, id); }
  );
}

bool AudioTab::dragging() const noexcept {
  if ((m_outputDeviceVolume.slider != nullptr && m_outputDeviceVolume.slider->dragging())
      || (m_inputDeviceVolume.slider != nullptr && m_inputDeviceVolume.slider->dragging())) {
    return true;
  }
  return std::ranges::any_of(m_programRows, [&](Flex* row) {
    auto* programRow = static_cast<ProgramVolumeRow*>(row);
    return programRow != nullptr && programRow->dragging();
  });
}

bool AudioTab::dismissTransientUi() {
  if (m_deviceMenuPopup == nullptr || !m_deviceMenuPopup->isOpen()) {
    return false;
  }
  m_deviceMenuPopup->close();
  return true;
}

std::unique_ptr<Flex> AudioTab::createDeviceVolumeRow(DeviceVolumeRowSpec row) {
  const float scale = contentScale();
  auto device = ui::button({
      .out = &row.state.menuButton,
      .controlHeight = scale * 46,
      .enabled = false,
      .contentAlign = ButtonContentAlign::Start,
      .variant = ButtonVariant::Ghost,
      .padding = 0,
      .gap = scale * 8,
      .flexGrow = kIdentityGrow,
      .onClick = [this, state = &row.state, menu = row.deviceMenu] {
        if (!dismissTransientUi()) {
          openDeviceMenu(*state, menu);
        }
      },
  });
  device->setDirection(FlexDirection::Horizontal);
  device->setAlign(FlexAlign::Center);
  device->setHoverSuppressed(true);
  device->addChild(
      ui::column(
          {.align = FlexAlign::Stretch, .gap = scale * 3, .flexGrow = 1.0F},
          ui::label(
              {.text = i18n::tr(row.devicePrefixKey),
               .fontSize = scale * 15,
               .fontWeight = FontWeight::SemiBold,
               .maxLines = 1}
          ),
          ui::label(
              {.out = &row.state.deviceLabel,
               .fontSize = scale * 13,
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1,
               .ellipsize = TextEllipsize::Middle}
          )
      )
  );
  device->addChild(
      ui::glyph(
          {.glyph = "chevron-down", .glyphSize = 16 * scale, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      )
  );

  auto slider = volumeSlider(
      scale, &row.state.slider, sliderMaximum(),
      [this, state = &row.state, queueVolume = row.queueVolume](double value) {
        if (state->syncing || !m_audio) {
          return;
        }
        state->volumeDebounceTimer.stop();
        queueVolume(static_cast<float>(value));
        flushPendingVolumes();
        state->valueLabel->setText(std::format("{:.0f}%", value * 100));
      },
      [this, state = &row.state] {
        state->volumeDebounceTimer.stop();
        flushPendingVolumes();
      }
  );

  return ui::column(
      {.align = FlexAlign::Stretch, .gap = scale * 4},
      ui::row(
          {.align = FlexAlign::Center, .gap = scale * 10, .minHeight = scale * 48},
          iconButton(
              scale, std::string(row.muteGlyph),
              [this, toggleMute = row.toggleMute] {
                if (m_audio) {
                  toggleMute();
                }
              },
              &row.state.muteButton
          ),
          std::move(device), std::move(slider), mixerPercent(scale, &row.state.valueLabel)
      ),
      ui::row(
          {
              .out = &row.state.effectsProfileRow,
              .align = FlexAlign::Center,
              .gap = Style::spaceSm * scale,
              .visible = false,
              .participatesInLayout = false,
          },
          ui::label({
              .text = i18n::tr("control-center.audio.effects-profile") + ":",
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          ui::select({
              .out = &row.state.effectsProfileSelect,
              .placeholder = i18n::tr("control-center.audio.choose-effects-profile"),
              .fontSize = Style::fontSizeCaption * scale,
              .controlHeight = Style::controlHeightSm * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .glyphSize = Style::fontSizeBody * scale,
              .notifyOnReselect = true,
              .enabled = false,
              .surfaceOpacity = panelCardOpacity(),
              .height = Style::controlHeightSm * scale,
              .flexGrow = 1.0F,
          })
      )
  );
}

std::unique_ptr<Flex> AudioTab::create() {
  const float scale = contentScale();

  auto tab = ui::column(
      {.out = &m_rootLayout, .align = FlexAlign::Stretch, .gap = scale * 10},
      createDeviceVolumeRow({
          .state = m_outputDeviceVolume,
          .deviceMenu =
              {
                  .devices = [](const AudioState& state) -> std::span<const AudioNode> { return state.sinks; },
                  .defaultDeviceId = [](const AudioState& state) { return state.defaultSinkId; },
                  .activate = [this](std::uint32_t id) { m_audio->setDefaultSink(id); },
              },
          .devicePrefixKey = "control-center.audio.output-device-prefix",
          .muteGlyph = "volume",
          .queueVolume =
              [this](float value) {
                const AudioNode* sink = m_audio != nullptr ? m_audio->defaultSink() : nullptr;
                m_pendingSinkId = sink != nullptr ? sink->id : 0;
                m_pendingSinkVolume = std::clamp(value, 0.0F, sliderMaximum());
              },
          .toggleMute =
              [this] {
                const AudioNode* sink = m_audio->defaultSink();
                if (sink == nullptr) {
                  return;
                }

                m_audio->setSinkMuted(sink->id, !sink->muted);
                PanelManager::instance().refresh();
              },
      }),
      createDeviceVolumeRow({
          .state = m_inputDeviceVolume,
          .deviceMenu =
              {
                  .devices = [](const AudioState& state) -> std::span<const AudioNode> { return state.sources; },
                  .defaultDeviceId = [](const AudioState& state) { return state.defaultSourceId; },
                  .activate = [this](std::uint32_t id) { m_audio->setDefaultSource(id); },
              },
          .devicePrefixKey = "control-center.audio.input-device-prefix",
          .muteGlyph = "microphone",
          .queueVolume =
              [this](float value) {
                const AudioNode* source = m_audio != nullptr ? m_audio->defaultSource() : nullptr;
                m_pendingSourceId = source != nullptr ? source->id : 0;
                m_pendingSourceVolume = std::clamp(value, 0.0F, sliderMaximum());
              },
          .toggleMute =
              [this] {
                const AudioNode* source = m_audio->defaultSource();
                if (source == nullptr) {
                  return;
                }

                m_audio->setSourceMuted(source->id, !source->muted);
                PanelManager::instance().refresh();
              },
      })
  );
  tab->addChild(ui::separator({}));
  tab->addChild(
      ui::label(
          {.text = i18n::tr("control-center.audio.application-volumes"),
           .fontSize = 16 * scale,
           .fontWeight = FontWeight::SemiBold}
      )
  );

  auto programScroll = ui::scrollView({
      .out = &m_programScroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& scroll) {
        scroll.clearFill();
        scroll.clearBorder();
      },
  });

  m_programList = programScroll->content();
  m_programList->setDirection(FlexDirection::Vertical);
  m_programList->setAlign(FlexAlign::Stretch);
  m_programList->setGap(Style::spaceSm * scale);

  tab->addChild(std::move(programScroll));

  if (m_wayland != nullptr && m_renderContext != nullptr) {
    m_deviceMenuPopup = std::make_unique<ContextMenuPopup>(*m_wayland, *m_renderContext);
  }

  if (m_easyEffects != nullptr) {
    m_easyEffects->refreshProfiles();
    m_easyEffects->refreshActiveEffectsProfiles();
  }

  return tab;
}

void AudioTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }

  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
}

void AudioTab::doUpdate(Renderer& renderer) {
  if (!m_rootLayout) {
    return;
  }
  rebuildProgramVolumes(renderer);
  syncEffectsProfileControls(renderer);
  syncProgramVolumeRows();

  const float maximum = sliderMaximum();
  auto syncDevice = [maximum](
                        DeviceVolumeRowState& row, const AudioNode* device, bool canChoose, bool input,
                        std::uint32_t pendingId, float pendingVolume
                    ) {
    const std::string name = device ? audioDeviceLabel(*device) : "";
    row.menuButton->setEnabled(canChoose);
    row.menuButton->setTooltip(name);
    if (device) {
      row.deviceLabel->setText(name);
    } else if (canChoose) {
      row.deviceLabel->setText(
          i18n::tr(input ? "control-center.audio.no-input-selected" : "control-center.audio.no-output-selected")
      );
    } else {
      row.deviceLabel->setText(
          i18n::tr(input ? "control-center.audio.no-input-devices" : "control-center.audio.no-output-devices")
      );
    }
    const bool available = device && device->available;
    const bool muted = available && device->muted;
    row.muteButton->setEnabled(available);
    row.muteButton->setGlyph(input ? (muted ? "microphone-off" : "microphone") : (muted ? "volume-off" : "volume"));
    row.slider->setEnabled(available);
    row.slider->setOpacity(muted ? 0.45F : 1.0F);
    if (row.slider->dragging()) {
      return;
    }

    float volume = available ? std::max(0.0F, device->volume) : 0.0F;
    if (available && pendingId == device->id && pendingVolume >= 0.0F) {
      volume = pendingVolume;
    }
    // The label also reports levels above the configured slider range.
    row.syncing = true;
    row.slider->setRange(0.0F, maximum);
    row.slider->setValue(std::min(volume, maximum));
    row.syncing = false;
    row.valueLabel->setText(available ? std::format("{:.0f}%", volume * 100) : "—");
  };
  syncDevice(
      m_outputDeviceVolume, m_audio ? m_audio->defaultSink() : nullptr, m_audio && !m_audio->state().sinks.empty(),
      false, m_pendingSinkId, m_pendingSinkVolume
  );
  syncDevice(
      m_inputDeviceVolume, m_audio ? m_audio->defaultSource() : nullptr, m_audio && !m_audio->state().sources.empty(),
      true, m_pendingSourceId, m_pendingSourceVolume
  );
}

void AudioTab::onClose() {
  flushPendingVolumes(true);
  flushPendingProgramVolumes(true);
  m_outputDeviceVolume.volumeDebounceTimer.stop();
  m_inputDeviceVolume.volumeDebounceTimer.stop();
  m_programSinkDebounceTimer.stop();
  m_rootLayout = nullptr;
  m_outputDeviceVolume = {};
  m_inputDeviceVolume = {};
  m_lastEffectsProfileListKey.clear();
  m_programScroll = nullptr;
  m_programList = nullptr;
  m_programRows.clear();
  m_lastProgramListKey.clear();
  m_lastProgramSliderMax = -1.0F;
  m_deviceMenuPopup.reset();
  m_pendingSinkId = 0;
  m_pendingSourceId = 0;
  m_pendingSinkVolume = -1.0F;
  m_pendingSourceVolume = -1.0F;
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
  m_lastSentSinkVolume = -1.0F;
  m_lastSentSourceVolume = -1.0F;
  m_lastSinkCommitAt = {};
  m_lastSourceCommitAt = {};
}

void AudioTab::syncEffectsProfileControls(Renderer& /*renderer*/) {
  const auto outputProfiles = m_easyEffects != nullptr ? m_easyEffects->effectsProfiles(AudioEffectsProfileKind::Output)
                                                       : std::vector<std::string>{};
  const auto inputProfiles = m_easyEffects != nullptr ? m_easyEffects->effectsProfiles(AudioEffectsProfileKind::Input)
                                                      : std::vector<std::string>{};
  const std::string activeOutput =
      m_easyEffects != nullptr ? m_easyEffects->activeEffectsProfile(AudioEffectsProfileKind::Output) : std::string{};
  const std::string activeInput =
      m_easyEffects != nullptr ? m_easyEffects->activeEffectsProfile(AudioEffectsProfileKind::Input) : std::string{};

  std::string key = activeOutput;
  key.push_back('\n');
  for (const auto& profile : outputProfiles) {
    key += profile;
    key.push_back('\n');
  }
  key += "---input---\n";
  key += activeInput;
  key.push_back('\n');
  for (const auto& profile : inputProfiles) {
    key += profile;
    key.push_back('\n');
  }

  if (key == m_lastEffectsProfileListKey) {
    return;
  }

  m_lastEffectsProfileListKey = std::move(key);

  auto syncDirection = [this](
                           const std::vector<std::string>& profiles, const std::string& active, Flex* row,
                           Select* select, AudioEffectsProfileKind kind
                       ) {
    if (row == nullptr || select == nullptr) {
      return;
    }
    const bool hasProfiles = !profiles.empty();
    row->setVisible(hasProfiles);
    row->setParticipatesInLayout(hasProfiles);
    select->setEnabled(hasProfiles);
    select->setOnSelectionChanged(nullptr);
    select->setOptions(profiles);
    if (!hasProfiles) {
      select->clearSelection();
      select->setOnSelectionChanged(nullptr);
      return;
    }

    const auto selected = std::ranges::find(profiles, active);
    if (selected != profiles.end()) {
      select->setSelectedIndex(static_cast<std::size_t>(std::distance(profiles.begin(), selected)));
    } else {
      select->clearSelection();
    }

    select->setOnSelectionChanged([this, kind](std::size_t /*index*/, std::string_view profile) {
      if (m_easyEffects == nullptr || profile.empty()) {
        return;
      }
      if (!m_easyEffects->loadEffectsProfile(kind, profile)) {
        m_lastEffectsProfileListKey.clear();
      }
      PanelManager::instance().refresh();
    });
  };

  syncDirection(
      outputProfiles, activeOutput, m_outputDeviceVolume.effectsProfileRow, m_outputDeviceVolume.effectsProfileSelect,
      AudioEffectsProfileKind::Output
  );
  syncDirection(
      inputProfiles, activeInput, m_inputDeviceVolume.effectsProfileRow, m_inputDeviceVolume.effectsProfileSelect,
      AudioEffectsProfileKind::Input
  );
}

void AudioTab::rebuildProgramVolumes(Renderer& renderer) {
  uiAssertNotRendering("AudioTab::rebuildProgramVolumes");
  if (m_programList == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float sliderMax = sliderMaximum();
  const float sliderMaxAbs = std::abs(sliderMax - m_lastProgramSliderMax);

  auto identityKey = [](const std::vector<AudioNode>& devices) -> std::string {
    std::string key;
    const auto sorted = sortedDevices(devices);
    key.reserve(sorted.size() * 48);
    for (const auto& node : sorted) {
      key += std::to_string(node.id);
      key.push_back(':');
      key += node.applicationId;
      key.push_back(':');
      key += node.applicationBinary;
      key.push_back(':');
      key += node.applicationName;
      key.push_back('\n');
    }
    return key;
  };

  const bool connected = m_audio && m_audio->coreHandle();
  const std::string nextKey = connected ? identityKey(m_audio->state().programOutputs) : "unavailable_program_outputs";

  if (nextKey == m_lastProgramListKey && sliderMaxAbs < 0.0001F) {
    return;
  }

  while (!m_programList->children().empty()) {
    m_programList->removeChild(m_programList->children().front().get());
  }
  m_programRows.clear();

  if (!connected || m_audio->state().programOutputs.empty()) {
    m_programList->addChild(
        ui::label(
            {.text = i18n::tr(
                 connected ? "control-center.audio.no-application-audio" : "control-center.audio.unavailable-title"
             ),
             .fontSize = 14 * scale,
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        )
    );
  } else {
    const auto& state = m_audio->state();
    const auto players = allMprisPlayers(m_mpris);
    for (const auto& sink : sortedDevices(state.programOutputs)) {
      const MprisPlayerInfo* player = findMatchingPlayer(players, sink, sink.applicationName);
      auto row = std::make_unique<ProgramVolumeRow>(
          m_audio, sink.id, sliderMax, scale,
          [this, sinkId = sink.id](float value) { queueProgramSinkVolume(sinkId, value); },
          [this] { flushPendingProgramVolumes(true); }
      );
      row->syncFromNode(sink, player, sliderMax, players.size());
      row->setRoutingMenuRequestedCallback([this, streamId = sink.id](Node* anchor) {
        if (!dismissTransientUi()) {
          openProgramRoutingMenu(anchor, streamId);
        }
      });
      m_programRows.push_back(row.get());
      m_programList->addChild(std::move(row));
    }
  }

  m_programList->layout(renderer);
  m_lastProgramListKey = nextKey;
  m_lastProgramSliderMax = sliderMax;
}

void AudioTab::syncProgramVolumeRows() {
  if (m_audio == nullptr || m_programRows.empty()) {
    return;
  }

  const AudioState& state = m_audio->state();
  const float sliderMax = sliderMaximum();
  const std::vector<MprisPlayerInfo> players = allMprisPlayers(m_mpris);

  std::unordered_map<std::uint32_t, const AudioNode*> outputsById;
  outputsById.reserve(state.programOutputs.size());
  for (const auto& s : state.programOutputs) {
    outputsById.emplace(s.id, &s);
  }

  const auto tint = m_config != nullptr
      ? effectiveShellAppIconColorizationTint(m_config->config().shell, m_config->config().audio.colorizeIcons)
      : std::nullopt;
  for (Flex* node : m_programRows) {
    auto* row = static_cast<ProgramVolumeRow*>(node);
    if (row == nullptr) {
      continue;
    }
    row->setIconColorization(tint);
    const auto it = outputsById.find(row->id());
    if (it == outputsById.end()) {
      continue;
    }
    const MprisPlayerInfo* player = findMatchingPlayer(players, *it->second, it->second->applicationName);
    row->syncFromNode(*it->second, player, sliderMax, players.size());
  }
}

void AudioTab::queueProgramSinkVolume(std::uint32_t id, float value) {
  if (m_audio == nullptr || id == 0) {
    return;
  }

  const float sliderMax = sliderMaximum();
  m_pendingProgramSinkId = id;
  m_pendingProgramSinkVolume = std::clamp(value, 0.0F, sliderMax);

  m_programSinkDebounceTimer.stop();
  m_programSinkDebounceTimer.start(kVolumeCommitInterval, [this] { flushPendingProgramVolumes(false); });
}

void AudioTab::flushPendingProgramVolumes(bool) {
  if (m_audio == nullptr) {
    m_programSinkDebounceTimer.stop();
    m_pendingProgramSinkId = 0;
    m_pendingProgramSinkVolume = -1.0F;
    return;
  }

  const float sliderMax = sliderMaximum();

  if (m_pendingProgramSinkVolume >= 0.0F && m_pendingProgramSinkId != 0) {
    const auto sinkId = m_pendingProgramSinkId;
    const float volume = std::clamp(m_pendingProgramSinkVolume, 0.0F, sliderMax);
    m_audio->setProgramOutputVolume(sinkId, volume);
  }
  m_programSinkDebounceTimer.stop();
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
}

float AudioTab::sliderMaximum() const { return m_config ? maxAudioVolume(m_config->config().audio) : 1.0F; }

void AudioTab::flushPendingVolumes(bool force) {
  if (m_audio == nullptr) {
    m_outputDeviceVolume.volumeDebounceTimer.stop();
    m_inputDeviceVolume.volumeDebounceTimer.stop();
    m_pendingSinkId = 0;
    m_pendingSourceId = 0;
    m_pendingSinkVolume = -1.0F;
    m_pendingSourceVolume = -1.0F;
    return;
  }

  const float sliderMax = sliderMaximum();
  const bool outputDragging = m_outputDeviceVolume.slider != nullptr && m_outputDeviceVolume.slider->dragging();
  const bool inputDragging = m_inputDeviceVolume.slider != nullptr && m_inputDeviceVolume.slider->dragging();
  const auto now = std::chrono::steady_clock::now();

  if (m_pendingSinkVolume >= 0.0F) {
    m_pendingSinkVolume = std::clamp(m_pendingSinkVolume, 0.0F, sliderMax);
  }
  if (m_pendingSourceVolume >= 0.0F) {
    m_pendingSourceVolume = std::clamp(m_pendingSourceVolume, 0.0F, sliderMax);
  }

  if (m_pendingSinkVolume >= 0.0F) {
    const std::uint32_t sinkId = m_pendingSinkId;
    bool shouldSendSink = force;
    if (!shouldSendSink && sinkId != 0) {
      const float delta = std::abs(m_pendingSinkVolume - m_lastSentSinkVolume);
      shouldSendSink = delta >= 0.0001F;
    }
    if (shouldSendSink && !force && outputDragging) {
      const auto nextSendAt = m_lastSinkCommitAt + kVolumeCommitInterval;
      if (now < nextSendAt) {
        m_outputDeviceVolume.volumeDebounceTimer.start(
            std::chrono::duration_cast<std::chrono::milliseconds>(nextSendAt - now), [this] { flushPendingVolumes(); }
        );
        shouldSendSink = false;
      }
    }
    if (sinkId != 0 && shouldSendSink) {
      m_audio->setSinkVolume(sinkId, m_pendingSinkVolume);
      m_audio->emitVolumePreview(false, sinkId, m_pendingSinkVolume);
      m_lastSentSinkVolume = m_pendingSinkVolume;
      m_lastSinkCommitAt = std::chrono::steady_clock::now();
    }
    if (force || !outputDragging) {
      m_pendingSinkId = 0;
      m_pendingSinkVolume = -1.0F;
      m_outputDeviceVolume.volumeDebounceTimer.stop();
    }
  }

  if (m_pendingSourceVolume >= 0.0F) {
    const std::uint32_t sourceId = m_pendingSourceId;
    bool shouldSendSource = force;
    if (!shouldSendSource && sourceId != 0) {
      const float delta = std::abs(m_pendingSourceVolume - m_lastSentSourceVolume);
      shouldSendSource = delta >= 0.0001F;
    }
    if (shouldSendSource && !force && inputDragging) {
      const auto nextSendAt = m_lastSourceCommitAt + kVolumeCommitInterval;
      if (now < nextSendAt) {
        m_inputDeviceVolume.volumeDebounceTimer.start(
            std::chrono::duration_cast<std::chrono::milliseconds>(nextSendAt - now), [this] { flushPendingVolumes(); }
        );
        shouldSendSource = false;
      }
    }
    if (sourceId != 0 && shouldSendSource) {
      m_audio->setSourceVolume(sourceId, m_pendingSourceVolume);
      m_audio->emitVolumePreview(true, sourceId, m_pendingSourceVolume);
      m_lastSentSourceVolume = m_pendingSourceVolume;
      m_lastSourceCommitAt = std::chrono::steady_clock::now();
    }
    if (force || !inputDragging) {
      m_pendingSourceId = 0;
      m_pendingSourceVolume = -1.0F;
      m_inputDeviceVolume.volumeDebounceTimer.stop();
    }
  }
}

const DesktopEntry* AudioTab::matchDesktopEntryByTerm(std::string_view term, std::span<const DesktopEntry> entries) {
  const std::string trimmed = StringUtils::trim(term);
  if (trimmed.empty()) {
    return nullptr;
  }
  const std::string key = lowerIdentifier(trimmed);
  if (isBlankSearchKey(key)) {
    return nullptr;
  }
  // Entries are sorted by name, so prefer exact id, exact name, and exact reverse-DNS app suffix
  // before falling back to whole-token substring matching. Otherwise an unrelated launcher that
  // shares a vendor prefix (e.g. dev.noctalia.luciole for "noctalia") or icon (e.g. a browser
  // profile with Icon=librewolf) can win simply by sorting earlier alphabetically.
  for (const auto& entry : entries) {
    if (lowerIdentifier(entry.id) == key) {
      return &entry;
    }
  }
  for (const auto& entry : entries) {
    if (lowerIdentifier(entry.name) == key) {
      return &entry;
    }
  }
  for (const auto& entry : entries) {
    const std::string id = lowerIdentifier(entry.id);
    if (reverseDnsAppSegment(id) == key) {
      return &entry;
    }
  }
  for (const auto& entry : entries) {
    if (isValidDesktopMatch(key, entry)) {
      return &entry;
    }
  }
  return nullptr;
}
