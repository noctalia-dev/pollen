#pragma once

#include "config/config_origins.h"
#include "config/schema/diagnostics.h"
#include "config/toml.h"

#include <span>
#include <string>
#include <string_view>

struct Config;
struct DesktopWidgetsConfig;

namespace pollen::desktop::config {

  void restoreMonitorWidget(Config& candidate, const Config& active, std::string_view ownerPath);
  void restoreInvalidDesktopWidgets(
      DesktopWidgetsConfig& candidate, const DesktopWidgetsConfig& active, const schema::Diagnostics& diagnostics
  );

  // Validates an already merged and normalized effective config table. This is the
  // shared, side-effect-free semantic validation pass used by live reload and the CLI.
  schema::Diagnostics validateMergedConfig(const toml::table& merged, const ConfigOriginIndex& origins);

  struct ValidatedSources {
    toml::table merged;
    schema::Diagnostics diagnostics;
  };

  // Keep the validated snapshot so export never needs to reload the files.
  ValidatedSources validateConfigSources(
      std::string_view configDir, std::span<const std::string> systemConfigDirs, std::string_view overridesPath
  );

  // Validates exactly one TOML file. No config directory is scanned and no
  // saved Settings overrides are read.
  schema::Diagnostics validateConfigFile(std::string_view path);

} // namespace pollen::desktop::config
