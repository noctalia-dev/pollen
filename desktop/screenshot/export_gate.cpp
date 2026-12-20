#include "screenshot/export_gate.h"

namespace screenshot {

  ExportGate::Ticket ExportGate::begin(std::uint64_t revision) noexcept {
    m_inFlight = true;
    return Ticket{.session = m_session, .revision = revision};
  }

  ExportGate::Outcome ExportGate::complete(Ticket ticket, bool delivered, std::uint64_t currentRevision) noexcept {
    // A newer editor must stay untouched (export_gate_test: testCompletionAfterReopenIsStale).
    if (ticket.session != m_session) {
      return Outcome::Stale;
    }
    m_inFlight = false;
    return delivered && currentRevision == ticket.revision ? Outcome::Close : Outcome::KeepOpen;
  }

  void ExportGate::endSession() noexcept {
    ++m_session;
    m_inFlight = false;
  }

} // namespace screenshot
