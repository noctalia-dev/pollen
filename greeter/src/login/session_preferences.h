#pragma once

#include "login/sessions.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <sys/types.h>

namespace greeter {
  class SessionPreferences {
  public:
    static SessionPreferences load();
    static SessionPreferences load(
        const std::filesystem::path& config, uid_t configOwner, const std::filesystem::path& home,
        const std::filesystem::path& state = {}
    );

    std::size_t select(std::span<const Session> available, std::optional<uid_t> account) const;
    bool remember(uid_t account, std::string_view id) const;

  private:
    std::string m_default;
    std::filesystem::path m_historyRoot;
    bool m_dedicated = false;
    int historyDirectory(bool create) const;
  };
} // namespace greeter
