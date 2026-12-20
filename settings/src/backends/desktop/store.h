#pragma once

#include "pollen-desktop-ipc/client.h"

#include <expected>
#include <nlohmann/json.hpp>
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

    static bool hasSyncedKeysForPage(std::string_view pageId);

    std::expected<nlohmann::json, std::string> dump() const;
    std::expected<nlohmann::json, std::string>
    applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll = false) const;
    std::expected<std::vector<std::string>, std::string> paletteNames() const;

    std::expected<void, std::string> load(Model& model);
    std::expected<void, std::string> save(Model& model);
    std::expected<void, std::string> resetPage(Model& model, std::string_view pageId);

  private:
    static ipc::Deadline deadline();
    void hydrate(Model& model, const nlohmann::json& reply, std::string_view page = {});
    std::string m_socket;
    nlohmann::json m_base = nlohmann::json::object();
  };

} // namespace pollen::desktop
