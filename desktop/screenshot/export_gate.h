#pragma once

#include <cstdint>

namespace screenshot {

  // Invariants of the editor's asynchronous Copy/Save exports: one export at a time, completions from a closed
  // editor are ignored, and edits made while an export ran keep the editor open. Pinned by export_gate_test.
  class ExportGate {
  public:
    struct Ticket {
      std::uint64_t session = 0;
      std::uint64_t revision = 0;
    };

    enum class Outcome {
      Stale,    // the editor the export came from is gone; nothing changed
      KeepOpen, // failed, or edited since the export started
      Close,    // delivered what the editor still shows
    };

    // While true, further exports must be ignored.
    [[nodiscard]] bool inFlight() const noexcept { return m_inFlight; }
    // Marks an export of content at `revision` in flight.
    [[nodiscard]] Ticket begin(std::uint64_t revision) noexcept;
    [[nodiscard]] Outcome complete(Ticket ticket, bool delivered, std::uint64_t currentRevision) noexcept;
    // The editor closed or a new run started: detach any export in flight.
    void endSession() noexcept;

  private:
    bool m_inFlight = false;
    std::uint64_t m_session = 0;
  };

} // namespace screenshot
