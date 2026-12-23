#include "shell/control_center/tabs/audio/program_identity.h"

#include "core/log.h"
#include "dbus/mpris/mpris_service.h"
#include "icons/app_identity.h"
#include "pipewire/pipewire_service.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <span>
#include <utility>

namespace {

  constexpr Logger kLogProgramUi{"audio_tab"};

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

  std::string lowerIdentifier(std::string_view value) { return StringUtils::toLower(app_identity::desktopId(value)); }

  void pushUnique(std::vector<std::string>& values, std::string value) {
    if (value.empty()) {
      return;
    }
    if (!std::ranges::contains(values, value)) {
      values.push_back(std::move(value));
    }
  }

  void appendMatchToken(std::vector<std::string>& values, std::string value) {
    value = lowerIdentifier(value);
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

  std::vector<std::string> streamMatchTokens(const AudioNode& node) {
    std::vector<std::string> tokens;
    appendMatchToken(tokens, node.applicationId);
    appendMatchToken(tokens, node.applicationBinary);
    appendMatchToken(tokens, node.applicationName);
    appendMatchToken(tokens, node.iconName);
    return tokens;
  }

  std::vector<std::string> playerMatchTokens(const MprisPlayerInfo& player) {
    std::vector<std::string> tokens;
    appendMatchToken(tokens, player.desktopEntry);
    appendMatchToken(tokens, player.identity);
    appendMatchToken(tokens, player.busName);
    return tokens;
  }

  // Wine and Waydroid can expose a shared launcher or a generic audio label
  // instead of the application's identity. Only pass useful hints on.
  std::optional<DesktopEntry> desktopEntryForStream(const AudioNode& node, std::string_view displayName) {
    const bool waydroid = isWaydroidProgramStream(node);
    const auto appLabel = [waydroid](std::string_view text) {
      return waydroid || isGenericAudioLabel(text) || looksLikeRuntimeLauncher(text) ? std::string_view{} : text;
    };
    const std::string_view hints[] = {
        node.applicationId,
        looksLikeRuntimeLauncher(node.applicationBinary) ? std::string_view{} : node.applicationBinary,
        appLabel(node.applicationName),
        appLabel(displayName),
        waydroid ? std::string_view{} : node.name,
    };
    return app_identity::findByMetadata(hints, desktopEntries());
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

} // namespace

namespace program_identity {

  ProgramIdentity resolve(const AudioNode& node, const MprisPlayerInfo* player) {
    ProgramIdentity result;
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
    result.desktop = desktopEntryForStream(node, resolved);
    if (result.desktop && !result.desktop->name.empty() && !isGenericAudioLabel(result.desktop->name)) {
      resolved = result.desktop->name;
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

  std::string mediaTitle(const AudioNode& node, const MprisPlayerInfo* player, std::string_view displayName) {
    std::string title = node.streamTitle;
    if (title.empty() && !node.name.empty() && node.name != displayName) {
      title = node.name;
    }
    if (title == displayName || isGenericAudioLabel(title) || isLikelyFallbackStreamLabel(title)) {
      title.clear();
    }
    if (title.empty()) {
      title = nowPlayingLabel(player);
    }
    return title;
  }

  std::vector<std::string> iconNames(const AudioNode& node, std::string_view displayName) {
    return app_identity::programIconNames({
        .name = displayName,
        .binary = node.applicationBinary.empty() ? node.name : node.applicationBinary,
        .appId = node.applicationId,
        .icon = node.iconName,
        .gameRuntime = looksLikeRuntimeLauncher(node.applicationName)
            || looksLikeRuntimeLauncher(node.applicationBinary)
            || looksLikeRuntimeLauncher(node.applicationId)
            || isLikelyFallbackStreamLabel(node.streamTitle),
    });
  }

  const MprisPlayerInfo* findMatchingPlayer(const std::vector<MprisPlayerInfo>& players, const AudioNode& node) {
    const std::vector<std::string> streamTokens = streamMatchTokens(node);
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

  void
  logDesktopEntryMatchIfChanged(std::string& lastKey, std::uint32_t nodeId, const std::optional<DesktopEntry>& entry) {
    if (!entry || entry->id == lastKey) {
      return;
    }
    lastKey = entry->id;
    kLogProgramUi.debug(
        "program stream desktop entry: pw.nodeId={} entry.id='{}' entry.name='{}' entry.path='{}'", nodeId, entry->id,
        entry->name, entry->path
    );
  }

  void logResolutionIfChanged(
      std::string& lastKey, const AudioNode& node, const MprisPlayerInfo* player, std::string_view resolvedAppName,
      std::size_t mprisPlayerCount
  ) {
    const std::string nextKey = programResolutionIdentityKey(node, player, resolvedAppName);
    if (nextKey == lastKey) {
      return;
    }
    lastKey = nextKey;
    const std::vector<std::string> streamTokens = streamMatchTokens(node);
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

} // namespace program_identity
