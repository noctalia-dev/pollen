#pragma once

#include "pollen-desktop-ipc/client.h"

#include <expected>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pollen {
  class Model;
}

namespace pollen::desktop {

  class Store {
  public:
    explicit Store(std::string socket = {});

    bool available() const { return !m_socket.empty(); }
    const std::string& socketPath() const { return m_socket; }

    static bool isSyncedKey(std::string_view key);
    static bool hasSyncedKeysForPage(std::string_view pageId);

    std::expected<nlohmann::json, std::string> dump() const;
    std::expected<nlohmann::json, std::string>
    applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll = false) const;
    std::expected<std::vector<std::string>, std::string> paletteNames() const;
    std::expected<nlohmann::json, std::string> templates() const;

    std::expected<void, std::string> load(Model& model);
    std::expected<void, std::string> save(const Model& model, std::string_view key);
    std::expected<void, std::string> resetPage(Model& model, std::string_view pageId);

  private:
    static ipc::Deadline deadline();
    std::expected<void, std::string> hydrate(Model& model, const nlohmann::json& reply);
    std::string m_socket;
    nlohmann::json m_base = nlohmann::json::object();
    std::set<std::string, std::less<>> m_overridden;
  };

} // namespace pollen::desktop
