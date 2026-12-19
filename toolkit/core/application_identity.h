#pragma once

#include <string>
#include <string_view>

// Names the application that embeds the library. The consumer sets it once at startup, before using
// logging, asset lookup, XDG directory helpers, thumbnails, or debug environment flags.
struct ApplicationIdentity {
  // Asset and log file stem: the installed asset directory (<datadir>/<name>/assets) and log file (<name>.log).
  std::string name;
  // Prefix of the environment variables the library reads, for example <envPrefix>_LOG_LEVEL,
  // <envPrefix>_APP_ASSETS_DIR, <envPrefix>_CONFIG_HOME, and <envPrefix>_PROFILE.
  std::string envPrefix;
  // Optional XDG config/state/data subdirectory name; falls back to `name` when empty.
  std::string configName;
};

void setApplicationIdentity(ApplicationIdentity identity);

// Aborts if setApplicationIdentity() has not been called.
[[nodiscard]] const ApplicationIdentity& applicationIdentity();

// XDG config/state/data subdirectory name (`configName` if set, otherwise `name`).
[[nodiscard]] inline const std::string& applicationConfigName() {
  const auto& identity = applicationIdentity();
  return identity.configName.empty() ? identity.name : identity.configName;
}

// <envPrefix>_<suffix>
[[nodiscard]] std::string applicationEnvVar(std::string_view suffix);
