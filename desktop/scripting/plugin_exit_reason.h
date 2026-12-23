#pragma once

#include "scripting/script_runtime_types.h"

#include <optional>
#include <string>
#include <string_view>

namespace scripting {

  // While a plugin-manager disable/uninstall mutation synchronously rebuilds entry hosts,
  // make their ordinary stop() calls report the explicit plugin lifecycle reason. Scopes
  // are nest-safe per plugin and affect only runtimes whose name starts with
  // "<plugin-id>:".
  class PluginExitReasonScope {
  public:
    PluginExitReasonScope(std::string_view pluginId, ScriptExitReason reason);
    ~PluginExitReasonScope();

    PluginExitReasonScope(const PluginExitReasonScope&) = delete;
    PluginExitReasonScope& operator=(const PluginExitReasonScope&) = delete;

  private:
    std::string m_pluginId;
    std::optional<ScriptExitReason> m_previous;
  };

  // The reason set by the innermost live scope of the entry's plugin. `runtimeName` is "author/plugin:entry".
  std::optional<ScriptExitReason> pluginExitReasonFor(std::string_view runtimeName);

} // namespace scripting
