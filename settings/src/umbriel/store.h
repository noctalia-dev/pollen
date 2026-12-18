#pragma once

#include "model/model.h"

#include <nlohmann/json.hpp>

namespace pollen::umbriel {
  using Result = SettingsRegistry::SaveResult;
  using Json = nlohmann::json;

  class Store {
  public:
    [[nodiscard]] Result load(Model& model);
    [[nodiscard]] Result save(Model& model);
    StringList ruleTargets(std::string_view page) const;
    bool writable() const { return !m_path.empty(); }
    bool hasRuntimeOverrides() const { return m_runtime; }

  private:
    std::string m_socket, m_path;
    Json m_base, m_saved;
    bool m_runtime = false;
  };
} // namespace pollen::umbriel
