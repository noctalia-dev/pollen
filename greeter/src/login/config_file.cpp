#include "login/config_file.h"

#include <algorithm>
#include <format>

namespace greeter {
  namespace fs = std::filesystem;

  std::expected<ConfigFile, std::string> ConfigFile::read(const fs::path& path, uid_t owner) {
    g_autofd int directory = files::openDirectory(AT_FDCWD, path.parent_path().c_str(), owner);
    if (directory < 0) {
      if (errno == ENOENT) {
        return ConfigFile{};
      }
      return std::unexpected("unsafe or inaccessible configuration directory");
    }
    const auto contents = files::readFile(directory, path.filename().c_str(), owner, files::File::Config);
    if (!contents) {
      return std::unexpected("unsafe, unreadable or oversized configuration file");
    }
    ConfigFile config;
    try {
      config.settings = toml::parse(*contents);
    } catch (const toml::parse_error& error) {
      return std::unexpected(std::format("invalid TOML at line {}", error.source().begin.line));
    }

    const auto section = config.settings["greeter"];
    if (!section) {
      return config;
    }
    const auto* options = section.as_table();
    if (!options) {
      return std::unexpected("expected a [greeter] table");
    }
    for (const auto& [key, node] : *options) {
      const auto value = node.value<std::string_view>();
      if (!value || value->empty() || value->contains('\0')) {
        return std::unexpected("expected nonempty strings in [greeter]");
      }
      if (key == "user") {
        if (*value == "root"
            || (!g_ascii_isalpha(value->front()) && value->front() != '_')
            || !std::ranges::all_of(*value, [](unsigned char ch) {
                 return g_ascii_isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
               })) {
          return std::unexpected("invalid greeter.user");
        }
        config.user = *value;
      } else if (key == "keyring") {
        if (*value != "system" && *value != "none" && *value != "gnome" && *value != "kwallet" && *value != "oo7") {
          return std::unexpected("greeter.keyring must be system, none, gnome, kwallet or oo7");
        }
        config.keyring = *value;
      } else if (key == "state_dir") {
        config.stateDir = files::historyPath(*value);
        if (config.stateDir.empty()) {
          return std::unexpected("greeter.state_dir must be an absolute path to a private history directory");
        }
      } else {
        return std::unexpected("unknown option in [greeter], expected user, keyring or state_dir");
      }
    }
    return config;
  }
} // namespace greeter
