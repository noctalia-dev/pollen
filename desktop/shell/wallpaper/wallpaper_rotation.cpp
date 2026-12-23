#include "shell/wallpaper/wallpaper_rotation.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/random.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "system/directory_scanner.h"
#include "theme/theme_service.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <utility>

namespace {

  constexpr Logger kLog("wallpaper");

  std::int64_t currentSecond() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
  }

  std::vector<std::string> collectCandidates(const std::filesystem::path& directory, bool recursive) {
    std::vector<std::string> out;
    std::error_code ec;
    if (!std::filesystem::exists(directory, ec) || !std::filesystem::is_directory(directory, ec)) {
      return out;
    }

    if (recursive) {
      FileUtils::walkDirectoryTree(
          directory, [](const std::filesystem::directory_entry&) { return true; },
          [&out](const std::filesystem::directory_entry& entry) {
            std::error_code typeEc;
            if (entry.is_regular_file(typeEc) && !typeEc && DirectoryScanner::isImagePath(entry.path())) {
              out.push_back(entry.path().string());
            }
          }
      );
      return out;
    }

    for (const auto& entry : std::filesystem::directory_iterator(
             directory, std::filesystem::directory_options::skip_permission_denied, ec
         )) {
      if (ec) {
        break;
      }
      std::error_code typeEc;
      if (!entry.is_regular_file(typeEc) || typeEc) {
        continue;
      }
      if (DirectoryScanner::isImagePath(entry.path())) {
        out.push_back(entry.path().string());
      }
    }
    return out;
  }

  std::string pickAlphabetical(std::vector<std::string> candidates, const std::string& currentPath, int direction) {
    std::ranges::sort(candidates, StringUtils::naturalCaseInsensitiveLess);
    const auto it = std::ranges::find(candidates, currentPath);
    if (it == candidates.end()) {
      return candidates.front();
    }
    const auto n = candidates.size();
    const auto idx = static_cast<std::size_t>(std::distance(candidates.begin(), it));
    const std::size_t step = (direction < 0) ? n - 1 : 1;
    return candidates[(idx + step) % n];
  }

} // namespace

WallpaperRotation::WallpaperRotation(
    ConfigService& config, const pollen::desktop::theme::ThemeService& themeService,
    std::function<Outputs()> shownOutputs
)
    : m_config(config), m_themeService(themeService), m_shownOutputs(std::move(shownOutputs)) {
  const std::string stateDir = FileUtils::stateDir();
  if (!stateDir.empty()) {
    m_shuffleState.setStatePath(std::filesystem::path(stateDir) / "wallpaper_shuffle.json");
  }
}

void WallpaperRotation::setAutomationGate(std::function<bool()> gate) { m_automationGate = std::move(gate); }

bool WallpaperRotation::automationAllowed() const { return !m_automationGate || m_automationGate(); }

void WallpaperRotation::reset() {
  m_lastSecondStamp = -1;
  m_lastSwitchSecond = -1;
}

void WallpaperRotation::restartInterval() { m_lastSwitchSecond = currentSecond(); }

std::vector<WallpaperChange> WallpaperRotation::runStartupAutomation(const Outputs& outputs) {
  if (!m_config.config().wallpaper.automation.enabled || outputs.empty() || !automationAllowed()) {
    return {};
  }
  m_lastSecondStamp = m_lastSwitchSecond = currentSecond();
  return rotate(outputs, "startup automation");
}

void WallpaperRotation::onSecondTick() {
  const auto& wallpaper = m_config.config().wallpaper;
  if (!wallpaper.enabled) {
    return;
  }

  const std::int64_t secondStamp = currentSecond();
  if (secondStamp == m_lastSecondStamp) {
    return;
  }
  m_lastSecondStamp = secondStamp;

  const auto& automation = wallpaper.automation;
  if (!automation.enabled
      || (m_lastSwitchSecond >= 0
          && (secondStamp - m_lastSwitchSecond) < static_cast<std::int64_t>(automation.intervalSeconds))
      || !automationAllowed()) {
    return;
  }
  const Outputs outputs = m_shownOutputs();
  if (outputs.empty()) {
    return;
  }

  ConfigService::WallpaperBatch batch(m_config);
  rotate(outputs, "automation");
  m_lastSwitchSecond = secondStamp;
}

std::optional<std::chrono::system_clock::time_point> WallpaperRotation::nextAutomationDeadline() const {
  const auto& wallpaper = m_config.config().wallpaper;
  if (!wallpaper.enabled || !wallpaper.automation.enabled || !automationAllowed() || m_shownOutputs().empty()) {
    return std::nullopt;
  }

  using namespace std::chrono;
  // No switch yet: onSecondTick() rotates on the very next tick.
  if (m_lastSwitchSecond < 0) {
    return system_clock::now();
  }
  return system_clock::time_point{
      seconds{m_lastSwitchSecond + static_cast<std::int64_t>(wallpaper.automation.intervalSeconds)}
  };
}

WallpaperRotation::Outcome WallpaperRotation::switchTo(Pick pick, std::optional<std::string_view> connector) {
  const auto& wallpaper = m_config.config().wallpaper;
  if (!wallpaper.enabled) {
    return Outcome::Unavailable;
  }
  Outputs outputs = m_shownOutputs();
  if (connector) {
    std::erase_if(outputs, [&](const WaylandOutput* output) { return output->connectorName != *connector; });
  }
  if (outputs.empty()) {
    return Outcome::Unavailable;
  }

  ConfigService::WallpaperBatch batch(m_config);
  if (connector || wallpaper.perMonitorDirectories) {
    const auto [hasCandidates, changes] = switchEach(outputs, pick, "ipc");
    if (!changes.empty()) {
      return Outcome::Changed;
    }
    return hasCandidates ? Outcome::NoChange : Outcome::Unavailable;
  }

  const auto picked = pickPath(nullptr, pick);
  if (!picked) {
    return Outcome::Unavailable;
  }
  if (*picked == m_config.wallpaper().defaultPath()) {
    return Outcome::NoChange;
  }
  switchAll(outputs, *picked, "ipc");
  return Outcome::Changed;
}

std::vector<WallpaperChange> WallpaperRotation::rotate(const Outputs& outputs, std::string_view source) {
  const auto& wallpaper = m_config.config().wallpaper;
  const Pick pick =
      wallpaper.automation.order == WallpaperAutomationConfig::Order::Alphabetical ? Pick::Next : Pick::Random;
  if (wallpaper.perMonitorDirectories) {
    return switchEach(outputs, pick, source).changes;
  }
  const auto picked = pickPath(nullptr, pick);
  // Also applied when the default already has this path: an output can still show another one.
  return picked ? switchAll(outputs, *picked, source) : std::vector<WallpaperChange>{};
}

WallpaperRotation::EachResult
WallpaperRotation::switchEach(std::span<const WaylandOutput* const> outputs, Pick pick, std::string_view source) {
  EachResult result;
  for (const WaylandOutput* output : outputs) {
    auto picked = pickPath(output, pick);
    if (!picked) {
      continue;
    }
    result.hasCandidates = true;
    if (*picked == m_config.wallpaper().pathFor(output->connectorName)) {
      continue;
    }
    m_config.setWallpaperPath(output->connectorName, *picked);
    kLog.info("{} set {} → {}", source, output->connectorName, *picked);
    result.changes.push_back({.path = std::move(*picked), .connector = output->connectorName});
  }
  return result;
}

std::vector<WallpaperChange>
WallpaperRotation::switchAll(const Outputs& outputs, const std::string& path, std::string_view source) {
  std::vector<std::string> connectors;
  std::vector<WallpaperChange> changes;
  connectors.reserve(outputs.size());
  changes.reserve(outputs.size());
  for (const WaylandOutput* output : outputs) {
    connectors.push_back(output->connectorName);
    changes.push_back({.path = path, .connector = output->connectorName});
  }
  m_config.setWallpaperPath(std::nullopt, path, connectors);
  kLog.info("{} set all outputs → {}", source, path);
  return changes;
}

std::optional<std::string> WallpaperRotation::pickPath(const WaylandOutput* output, Pick pick) {
  const auto& config = m_config.config();
  const ThemeMode mode = wallpaper::effectiveThemeMode(shellThemeMode(config.theme), m_themeService.isLightMode());
  const std::string directory = output != nullptr
      ? wallpaper::resolveWallpaperDirectory(config.wallpaper, *output, mode)
      : wallpaper::resolveGlobalWallpaperDirectory(config.wallpaper, mode);
  std::vector<std::string> candidates = collectCandidates(directory, config.wallpaper.automation.recursive);
  if (candidates.empty()) {
    return std::nullopt;
  }

  const std::string currentPath =
      output != nullptr ? m_config.wallpaper().pathFor(output->connectorName) : m_config.wallpaper().defaultPath();
  switch (pick) {
  case Pick::Random: {
    const std::string scope = output != nullptr ? "output:" + output->connectorName : "global";
    return m_shuffleState.pick(scope, directory, candidates, currentPath, Random::randomFloat(0.0F, 1.0F));
  }
  case Pick::Next:
    return pickAlphabetical(std::move(candidates), currentPath, 1);
  case Pick::Previous:
    return pickAlphabetical(std::move(candidates), currentPath, -1);
  }
  std::unreachable();
}
