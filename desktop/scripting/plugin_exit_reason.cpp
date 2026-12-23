#include "scripting/plugin_exit_reason.h"

#include <mutex>
#include <unordered_map>

namespace scripting {

  namespace {
    std::mutex g_pluginExitReasonsMutex;
    std::unordered_map<std::string, ScriptExitReason> g_pluginExitReasons;
  } // namespace

  std::optional<ScriptExitReason> pluginExitReasonFor(std::string_view runtimeName) {
    const auto separator = runtimeName.find(':');
    if (separator == std::string_view::npos) {
      return std::nullopt;
    }
    std::scoped_lock lock(g_pluginExitReasonsMutex);
    const auto it = g_pluginExitReasons.find(std::string(runtimeName.substr(0, separator)));
    return it != g_pluginExitReasons.end() ? std::optional(it->second) : std::nullopt;
  }

  PluginExitReasonScope::PluginExitReasonScope(std::string_view pluginId, ScriptExitReason reason)
      : m_pluginId(pluginId) {
    std::scoped_lock lock(g_pluginExitReasonsMutex);
    if (const auto it = g_pluginExitReasons.find(m_pluginId); it != g_pluginExitReasons.end()) {
      m_previous = it->second;
    }
    g_pluginExitReasons[m_pluginId] = reason;
  }

  PluginExitReasonScope::~PluginExitReasonScope() {
    std::scoped_lock lock(g_pluginExitReasonsMutex);
    if (m_previous.has_value()) {
      g_pluginExitReasons[m_pluginId] = *m_previous;
    } else {
      g_pluginExitReasons.erase(m_pluginId);
    }
  }

} // namespace scripting
