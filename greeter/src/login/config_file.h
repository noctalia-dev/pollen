#pragma once

#include "login/files.h"

#include <expected>
#include <filesystem>
#include <string>
#include <toml++/toml.hpp>

namespace greeter {
  struct ConfigFile {
    toml::table settings;
    std::string user;
    std::string keyring = "system";
    std::filesystem::path stateDir;

    static std::expected<ConfigFile, std::string>
    read(const std::filesystem::path& path = files::configPath, uid_t owner = 0);
  };
} // namespace greeter
