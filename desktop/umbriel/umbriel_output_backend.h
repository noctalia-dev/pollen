#pragma once

#include "umbriel/umbriel_event_handler.h"

#include <optional>
#include <string>
#include <string_view>

namespace compositors::umbriel {
  class UmbrielRuntime;
} // namespace compositors::umbriel

// Caches the focused output from the persistent event stream.
// The focused workspace names the output even when that workspace is empty.
class UmbrielOutputBackend final : public compositors::umbriel::UmbrielEventHandler {
public:
  explicit UmbrielOutputBackend(compositors::umbriel::UmbrielRuntime& runtime);

  const std::optional<std::string>& focusedOutputName() const noexcept { return m_focusedOutput; }

  void handleEvent(std::string_view event, const nlohmann::json& data) override;
  void handleStreamReset() override;

private:
  std::optional<std::string> m_focusedOutput;
};
