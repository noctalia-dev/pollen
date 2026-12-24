#include "config/config_service.h"

#include "app/build_info.h"
#include "cli/help.h"
#include "config/atomic_file.h"
#include "config/config_compare.h"
#include "config/config_export.h"
#include "config/config_merge.h"
#include "config/config_parse.h"
#include "config/config_validate.h"
#include "config/interface_settings.h"
#include "config/output_config_resolve.h"
#include "config/override_table.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_sections.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"
#include "config/toml_json.h"
#include "config/widget_config.h"
#include "config/widget_settings_registry.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/scoped_timer.h"
#include "dbus/upower/upower_service.h"
#include "i18n/i18n.h"
#include "ipc/ipc_service.h"
#include "launcher/launcher_provider.h"
#include "notification/notification_manager.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/gtk.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_manifest.h"
#include "shell/bar/widget_gesture_defaults.h"
#include "shell/bar/widgets/dock/definition.h"
#include "shell/bar/widgets/dock/geometry.h"
#include "shell/control_center/control_registry.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "system/distro_info.h"
#include "system/hardware_info.h"
#include "util/file_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <optional>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace schema = pollen::desktop::config::schema;

namespace {

  constexpr std::chrono::milliseconds kWatchReloadDebounce{150};

  constexpr Logger kLog("config");

  std::expected<toml::table, std::string> parseConfigSet(std::string_view path, std::string_view value) {
    if (path.find_first_of("\r\n=#") != std::string_view::npos) {
      return std::unexpected("invalid config path");
    }
    try {
      // Parse the dotted key independently so a quoted segment cannot consume part of the value.
      auto delta = toml::parse(std::format("{} = 0", path));
      auto parsed = toml::parse(std::format("value = {}", value));
      if (parsed.size() != 1) {
        return std::unexpected("expected a single TOML value");
      }
      auto* table = &delta;
      while (auto* child = table->begin()->second.as_table()) {
        table = child;
      }
      table->insert_or_assign(table->begin()->first, std::move(*parsed.get("value")));
      return delta;
    } catch (const toml::parse_error& e) {
      return std::unexpected(std::format("invalid TOML: {}", e.description()));
    }
  }

  std::optional<std::string> componentOwnerId(std::string_view ownerPath, std::string_view prefix) {
    if (!ownerPath.starts_with(prefix) || ownerPath.size() <= prefix.size()) {
      return std::nullopt;
    }
    return std::string(ownerPath.substr(prefix.size()));
  }

  void restoreInvalidComponents(
      Config& candidate, const Config& active, const pollen::desktop::config::schema::Diagnostics& diagnostics
  ) {
    const auto restorePlacementWidget = [](std::vector<DesktopWidgetState>& candidateWidgets,
                                           const std::vector<DesktopWidgetState>& activeWidgets,
                                           const std::string& id) {
      const auto candidateWidget = std::ranges::find(candidateWidgets, id, &DesktopWidgetState::id);
      const auto activeWidget = std::ranges::find(activeWidgets, id, &DesktopWidgetState::id);
      if (activeWidget != activeWidgets.end()) {
        if (candidateWidget != candidateWidgets.end()) {
          *candidateWidget = *activeWidget;
        } else {
          candidateWidgets.push_back(*activeWidget);
        }
      } else if (candidateWidget != candidateWidgets.end()) {
        candidateWidgets.erase(candidateWidget);
      }
    };

    for (const auto& entry : diagnostics.entries) {
      if (entry.severity != pollen::desktop::config::schema::Diagnostics::Severity::Error
          || entry.recoveryScope != pollen::desktop::config::schema::Diagnostics::RecoveryScope::Component) {
        continue;
      }
      if (const auto barId = componentOwnerId(entry.ownerPath, "widget.")) {
        candidate.widgets.erase(*barId);
        if (const auto activeWidget = active.widgets.find(*barId); activeWidget != active.widgets.end()) {
          candidate.widgets.emplace(*barId, activeWidget->second);
        }
      } else if (const auto desktopId = componentOwnerId(entry.ownerPath, "desktop_widgets.widget.")) {
        restorePlacementWidget(candidate.desktopWidgets.widgets, active.desktopWidgets.widgets, *desktopId);
      }
    }
  }

  const std::vector<KeyChord>& keybindSet(const KeybindsConfig& keybinds, KeybindAction action) {
    switch (action) {
    case KeybindAction::Validate:
      return keybinds.validate;
    case KeybindAction::Cancel:
      return keybinds.cancel;
    case KeybindAction::Left:
      return keybinds.left;
    case KeybindAction::Right:
      return keybinds.right;
    case KeybindAction::Up:
      return keybinds.up;
    case KeybindAction::Down:
      return keybinds.down;
    case KeybindAction::TabNext:
      return keybinds.tabNext;
    case KeybindAction::TabPrevious:
      return keybinds.tabPrevious;
    case KeybindAction::CategoryNext:
      return keybinds.categoryNext;
    case KeybindAction::CategoryPrevious:
      return keybinds.categoryPrevious;
    case KeybindAction::Delete:
      return keybinds.deleteEntry;
    case KeybindAction::Copy:
      return keybinds.copy;
    case KeybindAction::Save:
      return keybinds.save;
    case KeybindAction::SelectAll:
      return keybinds.selectAll;
    }
    return keybinds.validate;
  }

  std::string readTextFile(const std::filesystem::path& path, std::string* error = nullptr) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
      if (error != nullptr) {
        *error = "open failed";
      }
      return {};
    }

    std::ostringstream out;
    out << in.rdbuf();
    if (!in.good() && !in.eof()) {
      if (error != nullptr) {
        *error = "read failed";
      }
      return {};
    }
    if (error != nullptr) {
      error->clear();
    }
    return out.str();
  }

} // namespace

// ── Lifecycle ────────────────────────────────────────────────────────────────

ConfigService::WallpaperBatch::WallpaperBatch(ConfigService& config) : m_config(config) {
  ++m_config.m_wallpaperBatchDepth;
}

ConfigService::WallpaperBatch::~WallpaperBatch() {
  --m_config.m_wallpaperBatchDepth;
  if (m_config.m_wallpaperBatchDepth == 0 && m_config.m_wallpaperBatchDirty) {
    m_config.m_wallpaperBatchDirty = false;
    m_config.notifyWallpaperChange();
  }
}

ConfigService::ConfigService() {
  m_configDir = FileUtils::configDir();

  // Resolve the overrides path; create the state dir eagerly so writes don't
  // race with directory creation later.
  if (auto dir = FileUtils::stateDir(); !dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    m_overridesPath = dir + pollen::desktop::config::kOverridesSuffix;
    m_stateStore.setPath(dir + "/state.toml");
  }

  // Start watching before the first load: loadAll() reconciles include watches, and doing that
  // before start() records the config dir as an include, which a later refresh then unwatches.
  m_watcher.start(m_configDir, m_overridesPath);
  loadOverridesFromFile();
  m_stateStore.load();
  loadAll();
}

// ── Public interface ─────────────────────────────────────────────────────────

void ConfigService::addReloadCallback(ReloadCallback callback, std::string_view label) {
  m_reloadCallbacks.push_back({std::move(callback), std::string(label)});
}

void ConfigService::setNotificationManager(NotificationManager* manager) {
  m_notificationManager = manager;
  if (m_notificationManager != nullptr && !m_pendingError.empty()) {
    ConfigProblem pendingError = std::move(m_pendingError);
    m_pendingError = {};
    DeferredCall::callLater([this, pendingError = std::move(pendingError)] mutable {
      if (m_notificationManager == nullptr) {
        m_pendingError = std::move(pendingError);
        return;
      }
      setConfigParseError(std::move(pendingError));
    });
  }
}

void ConfigService::forceReload() {
  const auto oldDefault = m_wallpaperState.rawDefaultPath();
  const auto oldLast = m_wallpaperState.rawLastPath();
  const auto oldMonitors = m_wallpaperState.monitorPaths();

  loadAll();

  const bool wallpaperChanged =
      (oldDefault != m_wallpaperState.rawDefaultPath()
       || oldLast != m_wallpaperState.rawLastPath()
       || oldMonitors != m_wallpaperState.monitorPaths());
  if (wallpaperChanged && m_wallpaperChangeCallback) {
    m_wallpaperChangeCallback();
  }
  fireReloadCallbacks();
}

void ConfigService::fireReloadCallbacks() {
  for (const auto& sub : m_reloadCallbacks) {
    sub.callback();
  }
}

std::optional<bool> ConfigService::stateBool(std::string_view owner, std::string_view key) const {
  return m_stateStore.boolValue(owner, key);
}

bool ConfigService::setStateBool(std::string_view owner, std::string_view key, bool value) {
  return m_stateStore.setBool(owner, key, value);
}

bool ConfigService::stateOwnerValid(std::string_view owner) const { return m_stateStore.ownerValid(owner); }

bool ConfigService::stateContains(std::string_view owner, std::string_view key) const {
  return m_stateStore.contains(owner, key);
}

std::optional<std::vector<std::string>>
ConfigService::stateStringArray(std::string_view owner, std::string_view key) const {
  return m_stateStore.stringArrayValue(owner, key);
}

bool ConfigService::setStateStringArray(
    std::string_view owner, std::string_view key, const std::vector<std::string>& value
) {
  return m_stateStore.setStringArray(owner, key, value);
}

std::optional<std::string> ConfigService::stateString(std::string_view owner, std::string_view key) const {
  return m_stateStore.stringValue(owner, key);
}

bool ConfigService::setStateString(std::string_view owner, std::string_view key, std::string_view value) {
  return m_stateStore.setString(owner, key, value);
}

bool ConfigService::clearStateOwner(std::string_view owner) { return m_stateStore.clearOwner(owner); }

Config ConfigService::makeDefaultConfig() {
  Config config;
  pollen::desktop::config::seedBuiltinWidgets(config);
  pollen::desktop::config::parseConfigTable({}, config, false, false);
  return config;
}

void ConfigService::checkReload() {
  if (m_watcher.fd() < 0) {
    return;
  }

  const auto [configChanged, watchedOverridesChanged] = m_watcher.drain();
  bool overridesChanged = watchedOverridesChanged;

  // Skip the echo of our own write; an external edit changes the content and still reloads.
  if (overridesChanged && m_lastWrittenOverridesText.has_value()) {
    std::string readError;
    const std::string onDisk = readTextFile(m_overridesPath, &readError);
    if (readError.empty() && onDisk == *m_lastWrittenOverridesText) {
      overridesChanged = false;
    }
  }

  if (!configChanged && !overridesChanged) {
    return;
  }

  // Editors save in several steps (truncate then write, rename the old file away then write the
  // new one, write a temp file then rename it over). Reload once the burst settles so a half-saved
  // or briefly missing file is never applied.
  m_pendingConfigReload = m_pendingConfigReload || configChanged;
  m_pendingOverridesReload = m_pendingOverridesReload || overridesChanged;
  m_watchReloadTimer.start(kWatchReloadDebounce, [this] { applyPendingWatchReload(); });
}

void ConfigService::applyPendingWatchReload() {
  const bool overridesChanged = std::exchange(m_pendingOverridesReload, false);
  const bool configChanged = std::exchange(m_pendingConfigReload, false) || overridesChanged;

  const auto oldDefault = m_wallpaperState.rawDefaultPath();
  const auto oldLast = m_wallpaperState.rawLastPath();
  const auto oldMonitors = m_wallpaperState.monitorPaths();

  if (overridesChanged) {
    kLog.info("reloading {}", m_overridesPath);
    loadOverridesFromFile();
  }

  if (!configChanged) {
    return;
  }

  kLog.info("config changed, reloading");
  loadAll();
  const bool wallpaperChanged =
      (oldDefault != m_wallpaperState.rawDefaultPath()
       || oldLast != m_wallpaperState.rawLastPath()
       || oldMonitors != m_wallpaperState.monitorPaths());
  if (wallpaperChanged && m_wallpaperChangeCallback) {
    m_wallpaperChangeCallback();
  }
  fireReloadCallbacks();
}

// ── Private helpers ──────────────────────────────────────────────────────────

void ConfigService::loadOverridesFromFile() {
  m_overridesTable = toml::table{};
  m_wallpaperState.clear();
  m_overridesParseError = {};

  if (m_overridesPath.empty() || !std::filesystem::exists(m_overridesPath)) {
    m_persistedOverridesTable = toml::table{};
    return;
  }

  kLog.info("loading {}", m_overridesPath);
  try {
    m_overridesTable = toml::parse_file(m_overridesPath);
    m_persistedOverridesTable = m_overridesTable;
  } catch (const toml::parse_error& e) {
    auto origin = pollen::desktop::config::parseErrorOrigin(e, std::filesystem::path(m_overridesPath));
    kLog.warn("{}", origin.prefixed(e.description()));
    m_overridesParseError = ConfigProblem{std::move(origin), std::string(e.description())};
    m_overridesTable = toml::table{};
    return;
  }
  m_wallpaperState.loadFromTable(m_overridesTable);
}

void ConfigService::setConfigParseError(ConfigProblem problem) {
  if (problem.empty()) {
    // Dismiss any previous config-error notification.
    if (m_notificationManager != nullptr && m_configErrorNotificationId != 0) {
      m_notificationManager->close(m_configErrorNotificationId);
      m_configErrorNotificationId = 0;
    }
    m_pendingError = {};
    return;
  }

  if (m_notificationManager == nullptr) {
    m_pendingError = std::move(problem);
    return;
  }

  if (m_configErrorNotificationId != 0) {
    m_notificationManager->close(m_configErrorNotificationId);
  }
  // Title carries the location so the body has room for the whole message; with
  // no location to show, the title says what kind of problem this is instead.
  const bool located = problem.origin.valid();
  std::string title = located ? problem.origin.shortFormat(m_configDir) : std::string("Config error");
  std::string body = located ? "Error: " + problem.message : std::move(problem.message);
  m_configErrorNotificationId =
      m_notificationManager->addInternal("Pollen Desktop", std::move(title), std::move(body), Urgency::Critical, 0);
}

text::FontFamilies ConfigService::fontFamilies() const {
  const auto& font = m_config.shell.font;
  return {
      font.family.empty() ? m_systemFonts.regular : font.family,
      font.monospace.empty() ? m_systemFonts.monospace : font.monospace
  };
}

bool ConfigService::refreshInterfaceSettings() {
  auto theme = pollen::desktop::config::systemIconTheme();
  auto fonts = pollen::desktop::config::systemFonts(*this);
  const bool changed = (theme != m_systemIconTheme && m_config.shell.iconTheme.empty()) || fonts != m_systemFonts;
  m_systemIconTheme = std::move(theme);
  m_systemFonts = std::move(fonts);
  return changed;
}

void ConfigService::loadAll() {
  refreshInterfaceSettings();
  m_effectiveOverrideCache.clear();

  Config nextConfig;
  pollen::desktop::config::seedBuiltinWidgets(nextConfig);

  auto mergeResult =
      pollen::desktop::config::mergeConfigWithIncludes(m_configDir, pollen::desktop::config::systemConfigDirs());
  toml::table merged = std::move(mergeResult.merged);
  std::string firstError = std::move(mergeResult.firstError);
  const pollen::desktop::config::schema::SourceOrigin firstErrorOrigin = std::move(mergeResult.firstErrorOrigin);
  m_includeLoadedFiles = std::move(mergeResult.loadedFiles);
  m_includeDirs = std::move(mergeResult.watchedDirs);

  // Recorded after the config dir so the sidecar wins.
  pollen::desktop::config::ConfigOriginIndex origins = std::move(mergeResult.origins);
  if (!m_overridesPath.empty()) {
    origins.record(std::filesystem::path(m_overridesPath), m_overridesTable);
  }

  decltype(m_configFileCalendarAccountNames) calendarAccountNames;
  if (const auto* accounts = merged["calendar"]["account"].as_table()) {
    for (const auto& [id, account] : *accounts) {
      if (account.is_table()) {
        calendarAccountNames.emplace(id.str());
      }
    }
  }
  decltype(m_configFileBarNames) configFileBarNames;
  decltype(m_configFileMonitorOverrideNames) configFileMonitorOverrideNames;
  if (auto* barTblMap = merged["bar"].as_table()) {
    for (const auto& [barName, barNode] : *barTblMap) {
      auto* barTbl = barNode.as_table();
      if (barTbl == nullptr) {
        continue;
      }
      const std::string barNameStr(barName.str());
      configFileBarNames.insert(barNameStr);
      if (auto* monTblMap = (*barTbl)["monitor"].as_table()) {
        auto& monitorNames = configFileMonitorOverrideNames[barNameStr];
        for (const auto& [monName, monNode] : *monTblMap) {
          auto* monTbl = monNode.as_table();
          if (monTbl == nullptr) {
            continue;
          }
          if (auto match = (*monTbl)["match"].value<std::string>()) {
            monitorNames.insert(*match);
          } else {
            monitorNames.insert(std::string(monName.str()));
          }
        }
      }
    }
  }

  if (firstError.empty() && m_includeLoadedFiles.empty() && m_overridesTable.empty()) {
    kLog.info("no config files found, using defaults");
    m_lastChange = ConfigChangeSet{};
    m_config = makeDefaultConfig();
    m_configFileCalendarAccountNames.clear();
    m_configFileBarNames.clear();
    m_configFileMonitorOverrideNames.clear();
    m_wallpaperState.clear();
    setConfigParseError(m_overridesParseError);
    m_configTable = std::make_shared<const toml::table>(config_export::serialize(m_config));
    m_watcher.refreshIncludes(m_includeLoadedFiles, m_includeDirs);
    return;
  }

  pollen::desktop::config::mergeSettings(merged, m_overridesTable);

  ConfigProblem semanticError;
  if (!firstError.empty()) {
    semanticError = ConfigProblem{firstErrorOrigin, std::move(firstError)};
  } else if (!m_overridesParseError.empty()) {
    semanticError = m_overridesParseError;
  }
  ConfigProblem diagnosticError;
  schema::Diagnostics diagnostics;
  if (semanticError.empty()) {
    try {
      diagnostics = pollen::desktop::config::validateMergedConfig(merged, origins);
      std::size_t errorCount = 0;
      for (const auto& entry : diagnostics.entries) {
        if (entry.severity == schema::Diagnostics::Severity::Error) {
          if (entry.recoveryScope == schema::Diagnostics::RecoveryScope::Document) {
            if (semanticError.empty()) {
              semanticError = ConfigProblem::from(entry);
            }
            kLog.warn("{}", entry.describe());
            continue;
          }
          ++errorCount;
          if (diagnosticError.empty()) {
            diagnosticError = ConfigProblem::from(entry);
          }
        }
        kLog.warn("{}", entry.describe());
      }
      if (errorCount > 1) {
        diagnosticError.message += std::format(" (and {} more config errors)", errorCount - 1);
      }
    } catch (const std::exception& e) {
      semanticError.origin = {};
      semanticError.message = e.what();
      kLog.warn("config validation error: {}", e.what());
    }
  }
  if (semanticError.empty()) {
    try {
      pollen::desktop::config::parseConfigTable(merged, nextConfig, true, false);
      restoreInvalidComponents(nextConfig, m_config, diagnostics);
    } catch (const std::exception& e) {
      semanticError.origin = {};
      semanticError.message = e.what();
      kLog.warn("config parse error: {}", e.what());
    }
  }

  if (semanticError.empty()) {
    m_lastChange = pollen::desktop::config::computeConfigChangeSet(m_config, nextConfig);
    m_config = std::move(nextConfig);
    // An identical account moved into handwritten config can no longer be removed from Settings.
    m_lastChange.calendar |= calendarAccountNames != m_configFileCalendarAccountNames;
    m_configFileCalendarAccountNames = std::move(calendarAccountNames);
    m_configFileBarNames = std::move(configFileBarNames);
    m_configFileMonitorOverrideNames = std::move(configFileMonitorOverrideNames);
    m_wallpaperState.loadFromTable(merged);
  } else if (!m_configTable) {
    m_lastChange = ConfigChangeSet{};
    m_config = makeDefaultConfig();
    m_configFileCalendarAccountNames.clear();
    m_configFileBarNames.clear();
    m_configFileMonitorOverrideNames.clear();
    m_wallpaperState.clear();
  } else {
    // Parse error with a usable previous config retained: fan out conservatively.
    m_lastChange = ConfigChangeSet{};
  }

  // semanticError already absorbed the merge / overrides errors above.
  setConfigParseError(!semanticError.empty() ? std::move(semanticError) : std::move(diagnosticError));

  // Included files may live in subdirectories or absolute paths outside the config
  // dir, and the include set can change on every reload, so reconcile their watches.
  m_watcher.refreshIncludes(m_includeLoadedFiles, m_includeDirs);

  m_configTable = std::make_shared<const toml::table>(config_export::serialize(m_config));
}

bool ConfigService::matchesKeybind(KeybindAction action, std::uint32_t sym, std::uint32_t modifiers) const {
  const auto& configured = keybindSet(m_config.keybinds, action);
  const auto active = configured.empty() ? defaultKeybindSet(action) : configured;
  return std::ranges::any_of(active, [sym, modifiers](const KeyChord& chord) {
    return keyChordMatches(chord, sym, modifiers);
  });
}

void ConfigService::registerIpc(IpcService& ipc, const UPowerService* upower) {
  ipc.bindRequest(pollen::desktop::ipc::cmd::configDump, [this, upower](const nlohmann::json&) -> IpcService::Result {
    return configDumpJson(upower);
  });

  ipc.bindRequest(pollen::desktop::ipc::cmd::iconTheme, [this](const nlohmann::json&) -> IpcService::Result {
    return iconTheme();
  });

  ipc.bindRequest(
      pollen::desktop::ipc::cmd::configOverrides, [this](const nlohmann::json& request) -> IpcService::Result {
        const auto unsetAll = request.find("unset_all");
        if (unsetAll != request.end() && !unsetAll->is_boolean()) {
          return std::unexpected("'unset_all' must be a boolean");
        }
        const nlohmann::json empty;
        return applyOverridesJson(
            request.contains("set") ? request["set"] : empty, request.contains("unset") ? request["unset"] : empty,
            unsetAll != request.end() && unsetAll->get<bool>()
        );
      }
  );

  ipc.bind(pollen::desktop::cli::msg::configReload, [this](const IpcService::Args&) -> IpcService::Result {
    forceReload();
    return nlohmann::json{{"effective", pollen::desktop::config::tomlTableToJson(*m_configTable)}};
  });

  ipc.bind(pollen::desktop::cli::msg::configGet, [this](const IpcService::Args& args) -> IpcService::Result {
    const auto path = args.positionals[0];
    const auto node = m_configTable->at_path(path);
    if (!node) {
      return std::unexpected(std::format("path not found: {}", path));
    }
    return pollen::desktop::config::tomlNodeToJson(*node.node());
  });

  ipc.bind(pollen::desktop::cli::msg::configSet, [this](const IpcService::Args& args) -> IpcService::Result {
    auto delta = parseConfigSet(args.positionals[0], args.positionals[1]);
    if (!delta) {
      return std::unexpected(std::move(delta.error()));
    }
    auto candidateOverrides = m_overridesTable;
    pollen::desktop::config::deepMerge(candidateOverrides, *delta);
    if (auto result = applyIpcOverrides(std::move(candidateOverrides)); !result) {
      return std::unexpected(std::move(result.error()));
    }
    return {};
  });
}

namespace {
  nlohmann::json homeControlsJson(const Config& config) {
    namespace home = pollen::desktop::ipc::control_center;
    auto controls = nlohmann::json::array();
    for (const auto& entry : ControlRegistry::catalog(config)) {
      controls.push_back({
          {home::kId, entry.id},
          {home::kLabel, entry.label},
          {home::kIcon, entry.icon},
          {home::kPresentation, entry.presentation == scripting::ControlPresentation::Tile ? home::kTile : home::kCard},
          {home::kAvailable, entry.available},
      });
    }
    return controls;
  }

  using nlohmann::json;

  std::string_view widgetControl(settings::WidgetControlKind control) {
    using enum settings::WidgetControlKind;
    switch (control) {
    case Bool:
      return "bool";
    case Int:
      return "int";
    case Double:
      return "double";
    case OptionalDouble:
      return "optional_double";
    case String:
      return "string";
    case File:
      return "file";
    case Folder:
      return "folder";
    case Glyph:
      return "glyph";
    case StringList:
      return "string_list";
    case StringMap:
      return "string_map";
    case Select:
      return "select";
    case ColorSpec:
      return "color";
    }
    std::unreachable();
  }

  json widgetConditions(const std::vector<settings::WidgetSettingVisibilityCondition>& conditions) {
    auto rows = json::array();
    for (const auto& condition : conditions) {
      rows.push_back({{"key", condition.key}, {"values", condition.values}, {"non_empty", condition.nonEmpty}});
    }
    return rows;
  }

  json widgetFieldJson(const settings::WidgetSettingSpec& spec, const Config& config, const UPowerService* upower) {
    const auto& field = spec.schema;
    json row{
        {"key", field.key},
        {"control", widgetControl(spec.control)},
        {"label", spec.literalLabel.empty() ? i18n::tr(spec.labelKey) : spec.literalLabel},
        {"description", spec.literalDescription.empty() ? i18n::tr(spec.descriptionKey) : spec.literalDescription},
        {"section", spec.group},
        {"section_label",
         spec.literalGroup.empty() ? i18n::tr("settings.entities.widget.settings.groups." + spec.group)
                                   : spec.literalGroup},
    };
    const auto toJson = [](const auto& value) -> json { return value; };
    row["default"] = spec.defaultFromConfig ? std::visit(toJson, spec.defaultFromConfig(config))
                                            : std::visit(toJson, field.defaultValue);
    if (field.minValue) {
      row["min"] = *field.minValue;
    }
    if (field.maxValue) {
      row["max"] = *field.maxValue;
    }
    if (field.step) {
      row["step"] = *field.step;
    }
    if (field.inheritsFromBar
        || field.key.starts_with("background.")
        || field.key == "font.family"
        || field.key == "font.weight"
        || field.key == "color"
        || field.key == "icon_color") {
      row["inherits_from_bar"] = true;
    }
    if (field.defaultValueCountsAsOverride) {
      row["default_value_counts_as_override"] = true;
    }
    if (spec.secret) {
      row["secret"] = true;
    }
    if (spec.integerValue) {
      row["integer_value"] = true;
    }
    if (spec.segmented) {
      row["segmented"] = true;
    }
    if (spec.stepper) {
      row["stepper"] = true;
    }
    if (spec.horizontalBarOnly) {
      row["horizontal_bar_only"] = true;
    }
    if (!spec.valueSuffix.empty()) {
      row["suffix"] = spec.valueSuffix;
    }
    if (!spec.extensions.empty()) {
      row["extensions"] = spec.extensions;
    }
    if (spec.control == settings::WidgetControlKind::ColorSpec) {
      row["allow_custom_color"] = spec.allowCustomColor;
    }
    if (spec.visibleWhen) {
      row["visible_when"] = {
          {"any", widgetConditions(spec.visibleWhen->any)}, {"all", widgetConditions(spec.visibleWhen->all)}
      };
    }
    for (const auto& option : spec.options) {
      row["options"].push_back(
          {{"value", option.value}, {"label", spec.literalLabels ? option.labelKey : i18n::tr(option.labelKey)}}
      );
    }
    if (spec.optionSource == settings::WidgetSettingOptionSource::Outputs) {
      row["option_source"] = "outputs";
    } else if (spec.optionSource == settings::WidgetSettingOptionSource::BatteryDevices) {
      row["option_source"] = "battery_devices";
      if (upower) {
        for (const auto& device : upower->batteryDevices()) {
          const auto& label = device.model.empty() ? device.nativePath : device.model;
          row["options"].push_back({{"value", device.path}, {"label", label.empty() ? device.path : label}});
        }
      }
    }
    return row;
  }

  json widgetTypesJson(
      const std::vector<settings::WidgetTypeInfo>& types, const Config& config, const UPowerService* upower
  ) {
    // Only plugins, config-derived defaults and live device lists vary between dumps in a given locale.
    static thread_local std::string language;
    static thread_local json cached = json::object();
    if (const auto current = i18n::Service::instance().language(); current != language) {
      cached.clear();
      language = current;
    }
    auto result = json::array();
    for (const auto& widget : types) {
      const auto& type = widget.type;
      if (const auto it = cached.find(type); it != cached.end()) {
        result.push_back(*it);
        continue;
      }
      const auto& caps = widget.capabilities;
      auto fields = json::array();
      bool cacheable = !widget.plugin;
      for (const auto& spec : settings::widgetSettingSpecs(type, nullptr)) {
        const auto& key = spec.schema.key;
        if ((!caps.text && (key.starts_with("font.") || key == "custom_label"))
            || (!caps.icon && (key == "show_glyph" || key == "icon_color"))
            || (key == "show_glyph"
                && (type == "active_window" || type == "battery" || type == "workspaces" || type == "dock"))
            || (!caps.actions && (key == "actions" || key == "scroll_repeat" || key == "enable_scroll"))
            || (type == "spacer"
                && (key == "color" || key == "background.foreground" || key == "show_tooltip" || key == "interactive"))
            || ((type == "text" || type == "custom_button") && key == "custom_label")) {
          continue;
        }
        if (spec.defaultFromConfig || spec.optionSource != settings::WidgetSettingOptionSource::Static) {
          cacheable = false;
        }
        fields.push_back(widgetFieldJson(spec, config, upower));
      }
      json row{
          {"type", type},
          {"label", widget.label},
          {"icon", widget.icon},
          {"plugin", widget.plugin},
          {"capabilities", {{"text", caps.text}, {"icon", caps.icon}, {"actions", caps.actions}}},
      };
      row["fields"] = std::move(fields);
      if (cacheable) {
        cached[type] = row;
      }
      result.push_back(std::move(row));
    }
    return result;
  }

  namespace actions = pollen::desktop::ipc::widget_actions;

  nlohmann::json instanceActionsJson(const Config& config) {
    auto instances = nlohmann::json::object();
    for (const auto& [name, widget] : config.widgets) {
      const auto& type = widget.type.empty() ? name : widget.type;
      // Only microphone and speaker controls have different defaults within one type.
      if (type == "volume") {
        instances[name] = pollen::desktop::bar::defaultActionsForType(type, &widget);
      }
    }
    return instances;
  }

  nlohmann::json widgetActionsJson(const Config& config, const std::vector<settings::WidgetTypeInfo>& widgets) {
    using namespace pollen::desktop::bar;
    auto gestures = nlohmann::json::array();
    for (auto gesture : allGestures()) {
      gestures.push_back(gestureConfigKey(gesture));
    }
    namespace cli = pollen::desktop::cli;
    auto commands = nlohmann::json::array();
    for (const auto& command : cli::kMsgSubcommands) {
      // dmenu reads stdin in pollen-msg and never goes through desktop IPC.
      if (command.hidden || command.name == cli::msg::dmenu.name) {
        continue;
      }
      const auto key = std::format("settings.widgets.actions.commands.{}.", command.name);
      const auto label = i18n::Service::instance().lookup(key + "label");
      const auto description = i18n::Service::instance().lookup(key + "description");
      const bool required = !command.subcommands.empty()
          || std::ranges::any_of(command.positionals, &cli::Positional::required)
          || std::ranges::any_of(command.flags, &cli::Flag::required);
      commands.push_back({
          {actions::verb, command.name},
          {actions::label, label.empty() ? command.name : label},
          {actions::description, description.empty() ? command.summary : description},
          {actions::arguments, cli::renderArgsSpec(command)},
          {actions::required, required},
      });
    }
    auto types = nlohmann::json::object();
    for (const auto& widget : widgets) {
      if (!widget.capabilities.actions) {
        continue;
      }
      auto reserved = nlohmann::json::array();
      const auto mask = reservedGesturesForType(widget.type);
      for (auto gesture : allGestures()) {
        if (mask.contains(gesture)) {
          reserved.push_back(gestureConfigKey(gesture));
        }
      }
      types[widget.type] = {
          {actions::defaults, defaultActionsForType(widget.type)}, {actions::reserved, std::move(reserved)}
      };
    }
    return {
        {actions::gestures, std::move(gestures)},
        {actions::commands, std::move(commands)},
        {actions::types, std::move(types)},
        {actions::instances, instanceActionsJson(config)},
    };
  }

  nlohmann::json magnifiedDocks(const Config& config) {
    auto result = nlohmann::json::object();
    const auto collect = [&](const BarConfig& bar, const std::string& scope) {
      const auto add = [&](const std::string& name, const BarGroup* group) {
        const auto it = config.widgets.find(name);
        const auto* widget = it == config.widgets.end() ? nullptr : &it->second;
        if ((widget && !widget->type.empty() ? widget->type : name) != "dock") {
          return;
        }
        const auto background = group ? backgroundSpecFromGroup(bar, *group) : resolveWidgetBackgroundSpec(bar, widget);
        const auto size = shell::dock::metrics(
            dockWidgetDefinition().resolve(widget, name), static_cast<float>(bar.thickness),
            resolveWidgetContentScale(bar.scale, widget), background.enabled ? bar.widgetBackgroundThickness : 1.F,
            background.enabled && background.border ? background.borderWidth : 0.F
        );
        if (size.magnified) {
          result[bar.name][scope].push_back(name);
        }
      };
      for (const auto* lane : {&bar.startWidgets, &bar.centerWidgets, &bar.endWidgets}) {
        for (const auto& name : *lane) {
          if (!isGroupToken(name)) {
            add(name, nullptr);
          } else if (const auto* group = findBarGroup(bar, groupTokenId(name)); group && group->enabled) {
            for (const auto& member : group->members) {
              add(member, group);
            }
          }
        }
      }
    };
    for (const auto& bar : config.bars) {
      collect(bar, "");
      for (const auto& monitor : bar.monitorOverrides) {
        auto resolved = bar;
        pollen::desktop::config::applyBarMonitorOverride(resolved, monitor);
        collect(resolved, monitor.match);
      }
    }
    return result;
  }
} // namespace

nlohmann::json ConfigService::configDumpJson(const UPowerService* upower) const {
  namespace fonts = pollen::desktop::ipc::fonts;
  const auto widgetTypes = settings::widgetTypes();
  auto mergeResult =
      pollen::desktop::config::mergeConfigWithIncludes(m_configDir, pollen::desktop::config::systemConfigDirs());
  nlohmann::json dump{
      {"base", pollen::desktop::config::tomlTableToJson(mergeResult.merged)},
      {"overrides", pollen::desktop::config::tomlTableToJson(m_overridesTable)},
      {"effective", pollen::desktop::config::tomlTableToJson(*m_configTable)},
      {pollen::desktop::ipc::dock::kMagnifiedDocks, magnifiedDocks(m_config)},
      {actions::root, widgetActionsJson(m_config, widgetTypes)},
      {"overrides_path", m_overridesPath},
      {"wallpaper_path", m_wallpaperState.palettePath()},
      {pollen::desktop::ipc::gtk::systemIconTheme, m_systemIconTheme},
      {fonts::system, {{fonts::family, m_systemFonts.regular}, {fonts::monospace, m_systemFonts.monospace}}},
      {pollen::desktop::ipc::control_center::kControls, homeControlsJson(m_config)},
  };
  dump["widget_types"] = widgetTypesJson(widgetTypes, m_config, upower);
  return dump;
}

std::expected<nlohmann::json, std::string>
ConfigService::applyOverridesJson(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll) {
  toml::table candidateOverrides = unsetAll ? toml::table{} : m_overridesTable;
  if (!unset.is_null()) {
    if (!unset.is_array()) {
      return std::unexpected("'unset' must be an array of strings");
    }
    for (const auto& item : unset) {
      if (!item.is_string()) {
        return std::unexpected("'unset' entries must be strings");
      }
      auto parts = pollen::desktop::config::splitConfigPath(item.get_ref<const std::string&>());
      if (!parts) {
        return std::unexpected(parts.error());
      }
      // Resetting the last field must not delete a Settings-created bar or monitor (desktop_schema_test).
      pollen::desktop::config::eraseOverridePath(candidateOverrides, *parts, overridePreserveDepthForPath(*parts));
    }
  }
  if (!set.is_null()) {
    if (!set.is_object()) {
      return std::unexpected("'set' must be an object");
    }
    for (const auto& [key, val] : set.items()) {
      if (auto res = pollen::desktop::config::setTomlDotted(candidateOverrides, key, val); !res) {
        return std::unexpected(res.error());
      }
    }
  }

  if (auto result = applyIpcOverrides(std::move(candidateOverrides)); !result) {
    return std::unexpected(std::move(result.error()));
  }
  return nlohmann::json{
      {"overrides", pollen::desktop::config::tomlTableToJson(m_overridesTable)},
      {"effective", pollen::desktop::config::tomlTableToJson(*m_configTable)},
      {pollen::desktop::ipc::dock::kMagnifiedDocks, magnifiedDocks(m_config)},
      {actions::root, {{actions::instances, instanceActionsJson(m_config)}}},
  };
}

std::expected<void, std::string> ConfigService::applyIpcOverrides(toml::table candidateOverrides) {
  if (candidateOverrides != m_overridesTable) {
    const auto baselineDiagnostics = diagnosticsForOverrides(m_persistedOverridesTable);
    const auto candidateDiagnostics = diagnosticsForOverrides(candidateOverrides);
    const auto introduced = candidateDiagnostics.introducedDiagnosticsComparedTo(baselineDiagnostics);
    if (!introduced.entries.empty()) {
      std::ostringstream oss;
      bool first = true;
      for (const auto& entry : introduced.entries) {
        if (!first) {
          oss << "; ";
        }
        first = false;
        oss << entry.describe();
      }
      return std::unexpected(oss.str());
    }
    if (!commitOverrideTable(
            std::move(candidateOverrides), nullptr,
            {.baseline = &baselineDiagnostics, .candidate = &candidateDiagnostics}
        )) {
      return std::unexpected(m_lastMutationError.empty() ? "failed to write config overrides" : m_lastMutationError);
    }
  }

  return {};
}
