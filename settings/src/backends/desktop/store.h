#pragma once

#include "model/model.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop {
  using Result = SettingsState::SaveResult;
  using Json = nlohmann::json;

  class Store {
  public:
    struct Snapshot {
      std::string path;
      Json base, overrides, effective, palette, magnifiedDocks;
      bool operator==(const Snapshot&) const = default;
    };
    using ReadResult = std::expected<Snapshot, std::string>;

    explicit Store(std::string socket = {});
    [[nodiscard]] ReadResult read() const;
    [[nodiscard]] std::expected<bool, std::string> refresh(Model& model, Snapshot snapshot);
    [[nodiscard]] Result load(Model& model);
    [[nodiscard]] Result save(Model& model);
    bool writable() const { return !m_snapshot.path.empty(); }
    const Json& palette() const { return m_snapshot.palette; }
    void setPalette(Json colors) { m_snapshot.palette = std::move(colors); }

  private:
    void apply(Model& model, Snapshot snapshot);
    std::string m_socket;
    Snapshot m_snapshot;
  };
} // namespace pollen::desktop
