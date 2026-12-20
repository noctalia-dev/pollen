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
    bool refresh(Model& model, nlohmann::json snapshot);
    std::expected<std::vector<std::string>, std::string> paletteNames() const;

    std::expected<void, std::string> load(Model& model);
    std::expected<void, std::string> save(Model& model);
    std::expected<void, std::string> resetPage(Model& model, std::string_view pageId);

  private:
    static ipc::Deadline deadline();
    void hydrate(Model& model, nlohmann::json reply);
    std::expected<void, std::string>
    applyOverrides(Model& model, const nlohmann::json& set, const nlohmann::json& unset);
    std::string m_socket;
    nlohmann::json m_base, m_overrides, m_effective;
  };

} // namespace pollen::desktop
