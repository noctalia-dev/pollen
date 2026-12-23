#include "scripting/api/api_module_context.h"

#include "util/file_utils.h"

namespace scripting {

  std::filesystem::path ApiModuleContext::resolvePath(std::string_view path) const {
    if (path.empty()) {
      return {};
    }
    if (path[0] == '~') {
      return FileUtils::expandUserPath(std::string(path));
    }
    if (path[0] == '/') {
      return std::filesystem::path(path);
    }
    return pluginDir / path;
  }

} // namespace scripting
