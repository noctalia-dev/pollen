#include "screenshot/export_gate.h"
#include "test_check.h"

namespace {

  using screenshot::ExportGate;
  using Outcome = ExportGate::Outcome;

  void testEditDuringExportKeepsEditorOpen() {
    ExportGate gate;
    const auto ticket = gate.begin(3);
    TEST_CHECK(gate.complete(ticket, true, 4) == Outcome::KeepOpen);
    TEST_CHECK(!gate.inFlight());
  }

  void testCompletionAfterReopenIsStale() {
    ExportGate gate;
    const auto oldTicket = gate.begin(1);
    gate.endSession();
    TEST_CHECK(!gate.inFlight());
    const auto newTicket = gate.begin(1);
    TEST_CHECK(gate.complete(oldTicket, true, 1) == Outcome::Stale);
    TEST_CHECK(gate.inFlight());
    TEST_CHECK(gate.complete(newTicket, true, 1) == Outcome::Close);
  }

  void testSecondExportRefusedWhileInFlight() {
    ExportGate gate;
    TEST_CHECK(!gate.inFlight());
    (void)gate.begin(0);
    TEST_CHECK(gate.inFlight());
  }

  void testFailureKeepsEditorOpenAndReopensGate() {
    ExportGate gate;
    const auto ticket = gate.begin(2);
    TEST_CHECK(gate.complete(ticket, false, 2) == Outcome::KeepOpen);
    TEST_CHECK(!gate.inFlight());
  }

  void testUnchangedSuccessClosesAndReopensGate() {
    ExportGate gate;
    const auto ticket = gate.begin(5);
    TEST_CHECK(gate.complete(ticket, true, 5) == Outcome::Close);
    TEST_CHECK(!gate.inFlight());
  }

} // namespace

int main() {
  testEditDuringExportKeepsEditorOpen();
  testCompletionAfterReopenIsStale();
  testSecondExportRefusedWhileInFlight();
  testFailureKeepsEditorOpenAndReopensGate();
  testUnchangedSuccessClosesAndReopensGate();
  return 0;
}
