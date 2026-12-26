#pragma once

#include "pollen-desktop-ipc/qt.h"
#include "theme/kde_config.h"

#include <optional>
#include <string>

class ConfigService;

namespace pollen::desktop::theme {
  struct KdeChanges;

  class QtColorScheme {
  public:
    explicit QtColorScheme(ConfigService& config) : m_config(config) {}
    void prepareLogin() const;
    void apply(const std::string& id);
    ipc::qt::Catalog catalog() const;

  private:
    ConfigService& m_config;
    std::optional<std::string> m_choice;
    enum class Result { Ready, ChangedExternally, Failed };
    Result m_result = Result::Ready;
    Result syncAccount(const std::string& id, KdeConfig::Values values, KdeChanges& changed);
  };
} // namespace pollen::desktop::theme
