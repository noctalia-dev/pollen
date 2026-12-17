#include "core/application_identity.h"

// Linked whole into every test executable: toolkit code reads the application identity, which a
// program sets in main() and the tests set here before main() runs.
namespace {

  const bool kIdentitySet = [] {
    setApplicationIdentity({.name = "noctalia", .envPrefix = "NOCTALIA"});
    return true;
  }();

} // namespace
