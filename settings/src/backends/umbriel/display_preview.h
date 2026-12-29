#pragma once

#include "backends/umbriel/display_feedback.h"

#include <chrono>
#include <cstdint>
#include <nlohmann/json_fwd.hpp>

namespace pollen::umbriel {
  class Store;
  class DisplayPreview {
  public:
    enum class Error {
      RuntimeConflict,
      Outdated,
      Unsupported,
      Busy,
      NoDisplay,
      Rejected,
      TimedOut,
      RollbackFailed,
      Failed
    };
    explicit DisplayPreview(Store& store) : m_store(store) {}
    DisplayPreview(const DisplayPreview&) = delete;
    DisplayPreview& operator=(const DisplayPreview&) = delete;
    [[nodiscard]] std::expected<std::chrono::milliseconds, Error> begin(Model& model);
    [[nodiscard]] DisplayFeedback feedback(const Model& model) const;
    [[nodiscard]] SettingsState::SaveResult keep(Model& model, nlohmann::json* confirmed = nullptr);
    [[nodiscard]] SettingsState::SaveResult cancel();
    bool active() const { return m_id.has_value(); }

  private:
    Store& m_store;
    // Preview IDs are local to the compositor that issued them.
    std::string m_socket;
    std::optional<std::uint64_t> m_id;
    DisplayFeedback m_before;
  };
} // namespace pollen::umbriel
