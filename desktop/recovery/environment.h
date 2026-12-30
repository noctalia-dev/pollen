#pragma once

#include "core/application_identity.h"

#include <cstdlib>
#include <string>
#include <string_view>

namespace pollen::desktop::recovery {
  // Session instructions belong to this process, never to the apps it launches.
  inline std::string takeSessionVariable(std::string_view suffix) {
    const auto name = applicationEnvVar(suffix);
    const char* value = std::getenv(name.c_str());
    std::string result = value ? value : "";
    ::unsetenv(name.c_str());
    return result;
  }

  [[nodiscard]] inline bool takeSkipPlugins() { return takeSessionVariable("SKIP_PLUGINS") == "1"; }
} // namespace pollen::desktop::recovery
