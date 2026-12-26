#include "theme/generator/kde_color_scheme.h"

#include "config/atomic_file.h"
#include "theme/kde_color_notify.h"
#include "theme/kde_config.h"
#include "util/file_utils.h"

#include <filesystem>
#include <optional>
#include <string>

namespace pollen::desktop::theme {

  namespace {

    void setError(std::string* error, std::string message) {
      if (error != nullptr) {
        *error = std::move(message);
      }
    }

    std::optional<std::filesystem::perms> existingPermissions(const std::filesystem::path& path) {
      std::error_code statusError;
      const auto status = std::filesystem::status(path, statusError);
      if (statusError || !std::filesystem::exists(status)) {
        return std::nullopt;
      }
      return status.permissions();
    }

    std::filesystem::path kdeGlobalsPath() { return FileUtils::expandXdgBaseDir("$XDG_CONFIG_HOME/kdeglobals"); }

  } // namespace

  bool mergeKdeColorScheme(
      const std::filesystem::path& schemePath, const std::filesystem::path& kdeGlobalsPath, std::string* error
  ) {
    const auto scheme = KdeConfig::read(schemePath, true);
    if (!scheme || scheme->values.empty()) {
      setError(error, scheme ? "color scheme contains no groups: " + schemePath.string() : scheme.error());
      return false;
    }

    const auto globals = KdeConfig::read(kdeGlobalsPath, false);
    if (!globals) {
      setError(error, globals.error());
      return false;
    }
    auto updated = globals->values;
    for (const auto& [name, group] : scheme->values) {
      auto& target = updated[name];
      for (const auto& [key, value] : group) {
        target.insert_or_assign(key, value);
      }
    }
    const auto serialized = globals->serialize(updated);

    if (!writeTextFileAtomic(kdeGlobalsPath, serialized, existingPermissions(kdeGlobalsPath))) {
      setError(error, "failed to write " + kdeGlobalsPath.string());
      return false;
    }
    return true;
  }

  KdeColorSchemeApplyResult applyKdeColorScheme(const std::filesystem::path& schemePath) {
    KdeColorSchemeApplyResult result;
    const std::filesystem::path globalsPath = kdeGlobalsPath();
    if (!globalsPath.is_absolute()) {
      result.error = "failed to resolve $XDG_CONFIG_HOME/kdeglobals";
      return result;
    }
    if (!mergeKdeColorScheme(schemePath, globalsPath, &result.error)) {
      return result;
    }

    result.success = true;
    result.notificationError = notifyKdeAppearanceChanged({.colors = true});
    return result;
  }

} // namespace pollen::desktop::theme
