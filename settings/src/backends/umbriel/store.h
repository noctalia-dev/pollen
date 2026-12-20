#pragma once

#include "backends/umbriel/display_preview.h"
#include "model/model.h"

#include <chrono>
#include <nlohmann/json.hpp>

namespace pollen::umbriel {
  using Result = SettingsState::SaveResult;
  using Json = nlohmann::json;
  std::chrono::steady_clock::time_point deadline();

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
    DisplayPreview displays{*this};
    bool matchesDisplays(const Snapshot& snapshot) const;
    std::string_view writableSocket() const { return writable() ? std::string_view(m_socket) : std::string_view{}; }
    bool writable() const { return !m_path.empty(); }
    bool hasRuntimeOverrides() const { return m_runtime; }

  private:
    Result apply(Model& model, Snapshot snapshot);
    std::string m_socket, m_path;
    Json m_base, m_saved;
    std::vector<Monitor> m_inventory;
    bool m_runtime = false;
  };
} // namespace pollen::umbriel
