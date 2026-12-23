#pragma once

#include "config/toml.h"

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

namespace scripting {

  // Shell config paths the current load read via platform.getSetting. Written on the worker thread, read on the main
  // thread when the config snapshot changes.
  class ScriptSettingReads {
  public:
    void add(std::string_view path);
    void clear();
    // Whether any of the paths resolves to a different value. Either snapshot may be null.
    bool changedBetween(const toml::table* previous, const toml::table* current) const;

  private:
    mutable std::mutex m_mutex;
    std::unordered_set<std::string> m_paths;
  };

} // namespace scripting
