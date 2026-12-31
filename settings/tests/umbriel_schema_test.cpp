// Checks the catalog's Umbriel settings against `umbriel config schema --json`, so a renamed key, a new choice or a
// dropped default in Umbriel fails here before it reaches the window.
#include "backends/umbriel/schema.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <print>
#include <string>

namespace {
  // Meson reports this exit code as a skipped test.
  constexpr int kSkip = 77;

  std::string run(const std::string& command) {
    std::string out;
    const std::unique_ptr<FILE, int (*)(FILE*)> pipe(popen(command.c_str(), "r"), pclose);
    if (!pipe) {
      return out;
    }
    char buffer[4096];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof buffer, pipe.get())) > 0;) {
      out.append(buffer, n);
    }
    return out;
  }
} // namespace

int main() {
  using namespace pollen;
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");

  const char* binary = std::getenv("UMBRIEL");
  const auto output = run(std::string(binary ? binary : "umbriel") + " config schema --json 2>/dev/null");
  const auto schema = nlohmann::json::parse(output, nullptr, false);
  if (schema.is_discarded() || !schema.contains("options")) {
    std::println("umbriel config schema --json unavailable; set UMBRIEL to an Umbriel binary");
    return kSkip;
  }
  const auto unknown = umbriel::applySchema(schema.at("options"));
  for (const auto& id : unknown) {
    std::println(stderr, "{} does not match Umbriel", id);
  }
  return unknown.empty() ? EXIT_SUCCESS : EXIT_FAILURE;
}
