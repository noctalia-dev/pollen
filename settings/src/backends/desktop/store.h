#pragma once

#include "pollen-desktop-ipc/client.h"

#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace pollen::desktop {

  class Store {
  public:
    explicit Store(std::string socket = {});

    bool available() const { return !m_socket.empty(); }
    const std::string& socketPath() const { return m_socket; }

    std::expected<nlohmann::json, std::string> dump() const;
    std::expected<nlohmann::json, std::string>
    applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll = false) const;
    std::expected<std::vector<std::string>, std::string> paletteNames() const;
    std::expected<nlohmann::json, std::string> templates() const;

  private:
    static ipc::Deadline deadline();
    std::string m_socket;
  };

} // namespace pollen::desktop
