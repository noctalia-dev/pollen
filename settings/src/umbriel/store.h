#pragma once

#include "model/model.h"

#include <toml++/toml.hpp>

namespace pollen::umbriel {
  using Result = SettingsRegistry::SaveResult;

  class Store {
  public:
    [[nodiscard]] Result load(Model& model, std::string socket = {});
    bool connected() const { return !m_socket.empty(); }
    [[nodiscard]] Result save(Model& model);

  private:
    std::string m_socket;
    toml::table m_saved;
  };
} // namespace pollen::umbriel
