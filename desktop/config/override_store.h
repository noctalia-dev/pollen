#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace pollen::desktop {

  class OverrideStore {
  public:
    using Validator = std::function<std::expected<void, std::string>(const nlohmann::json& effective)>;

    OverrideStore(std::filesystem::path configDir, std::filesystem::path overridesPath);

    static OverrideStore fromXdg();

    std::expected<nlohmann::json, std::string> reload();
    nlohmann::json dump() const;
    std::expected<nlohmann::json, std::string>
    applyBatch(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll);

    void setValidator(Validator validator);
    const std::filesystem::path& configDir() const { return m_configDir; }
    const std::filesystem::path& overridesPath() const { return m_overridesPath; }

  private:
    std::expected<nlohmann::json, std::string> loadBase() const;
    std::expected<nlohmann::json, std::string> loadOverrides() const;
    std::expected<void, std::string> writeOverrides(const nlohmann::json& overrides) const;

    std::filesystem::path m_configDir;
    std::filesystem::path m_overridesPath;
    nlohmann::json m_base = nlohmann::json::object();
    nlohmann::json m_overrides = nlohmann::json::object();
    nlohmann::json m_effective = nlohmann::json::object();
    Validator m_validator;
  };

} // namespace pollen::desktop
