#pragma once

#include "model/model.h"

#include <chrono>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace pollen::umbriel {
  using Result = SettingsRegistry::SaveResult;
  using Json = nlohmann::json;

  class Store {
  public:
    struct Snapshot {
      std::string socket;
      Json layers;
      std::optional<std::vector<Monitor>> monitors;
    };

    using ReadResult = std::expected<Snapshot, std::string>;
    static ReadResult read();
    [[nodiscard]] std::expected<bool, std::string> refresh(Model& model, Snapshot snapshot);
    [[nodiscard]] Result load(Model& model);
    [[nodiscard]] Result save(Model& model);
    enum class PreviewError { RuntimeConflict, Outdated, Unsupported, Busy, Failed };
    [[nodiscard]] std::expected<std::chrono::milliseconds, PreviewError> previewDisplays(Model& model);
    [[nodiscard]] Result keepDisplays(Model& model);
    [[nodiscard]] Result endDisplayPreview();
    StringList ruleTargets(std::string_view page) const;

    bool writable() const { return !m_path.empty(); }

    bool hasRuntimeOverrides() const { return m_runtime; }

  private:
    Result apply(Model& model, Snapshot snapshot);
    std::string m_socket, m_path;
    Json m_base, m_saved;
    std::optional<std::uint64_t> m_preview;
    std::vector<Monitor> m_inventory;
    bool m_runtime = false;
  };
} // namespace pollen::umbriel
