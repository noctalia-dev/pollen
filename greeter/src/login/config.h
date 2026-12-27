#pragma once

#include "appearance.h"
#include "login/session_preferences.h"
#include "login/shared.h"

namespace greeter {
  struct LoginConfig {
    SessionPreferences sessions;
    Appearance appearance;
    PointerImages pointer;

    static LoginConfig load();
    static LoginConfig load(
        const std::filesystem::path& config, uid_t configOwner, const std::filesystem::path& home,
        const std::filesystem::path& state = {}, const std::filesystem::path& shared = {}
    );

  private:
    void parse(std::string_view contents, uid_t owner);
  };
} // namespace greeter
