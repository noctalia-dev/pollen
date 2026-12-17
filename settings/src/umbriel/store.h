#pragma once

#include "model/model.h"

#include <toml++/toml.hpp>

namespace pollen::umbriel {
  inline constexpr char settingsFile[] = "$XDG_STATE_HOME/pollen/umbriel.toml";
  using Result = SettingsRegistry::SaveResult;

  class Store {
  public:
    [[nodiscard]] Result load(Model& model);
    [[nodiscard]] Result save(Model& model);

  private:
    toml::table m_saved;
  };
} // namespace pollen::umbriel
