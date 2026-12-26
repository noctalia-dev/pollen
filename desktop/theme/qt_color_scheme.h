#pragma once

#include "pollen-desktop-ipc/qt.h"

#include <optional>
#include <string>

class ConfigService;

namespace pollen::desktop::theme {
  class QtColorScheme {
  public:
    explicit QtColorScheme(ConfigService& config) : m_config(config) {}
    void prepareLogin() const;
    void apply(const std::string& id);
    ipc::qt::Catalog catalog() const;

  private:
    ConfigService& m_config;
    std::optional<std::string> m_choice;
    enum class Result { Applied, Inactive, ChangedExternally, Failed };
    Result m_result = Result::Inactive;
    Result sync(const std::string& id);
  };
} // namespace pollen::desktop::theme
