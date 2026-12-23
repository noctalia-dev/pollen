#pragma once

#include "config/config_types.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <unordered_map>

class ClipboardService;
class CompositorPlatform;
class FileWatcher;
class HttpClient;
class MprisService;
class PipeWireSpectrum;

namespace scripting {

  class ScriptApiContext;

  inline std::string resolvePluginPath(const std::filesystem::path& pluginDir, const std::string& path) {
    if (path.empty() || path.front() == '/') {
      return path;
    }
    if (path.front() == '~') {
      if (const char* home = std::getenv("HOME")) {
        return std::string(home) + path.substr(1);
      }
      return path;
    }
    return (pluginDir / path).string();
  }

  struct PluginRuntimeContext {
    std::string entryId;
    std::filesystem::path sourcePath = {};
    std::filesystem::path pluginDir = {};
    std::unordered_map<std::string, WidgetSettingValue> settings;
    ScriptApiContext& scriptApi;
    FileWatcher* fileWatcher = nullptr;
    HttpClient* httpClient = nullptr;
    ClipboardService* clipboard = nullptr;
    CompositorPlatform* platform = nullptr;
    PipeWireSpectrum* audioSpectrum = nullptr;
    MprisService* mpris = nullptr;
  };

} // namespace scripting
