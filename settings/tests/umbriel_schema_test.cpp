// Checks the catalog's Umbriel settings against `umbriel config schema --json`, so a renamed key, a new choice or a
// dropped default in Umbriel fails here before it reaches the window.
#include "backends/umbriel/schema.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <cstdio>
#include <cstdlib>
#include <print>
#include <string>
#include <sys/wait.h>

namespace {
  // Meson reports this exit code as a skipped test.
  constexpr int kSkip = 77;

  int readSchema(std::string& out) {
    // The path is one quoted argument, including when it contains shell metacharacters.
    const char* command = std::getenv("UMBRIEL")
        ? R"(exec "$UMBRIEL" config schema --json)"
        : "command -v umbriel >/dev/null || exit 77; exec umbriel config schema --json";
    FILE* pipe = popen(command, "r");
    if (!pipe) {
      return EXIT_FAILURE;
    }
    char buffer[4096];
    while (const auto n = std::fread(buffer, 1, sizeof buffer, pipe)) {
      out.append(buffer, n);
    }
    const int status = pclose(pipe);
    if (status == -1 || !WIFEXITED(status)) {
      return EXIT_FAILURE;
    }
    if (WEXITSTATUS(status) == kSkip && !std::getenv("UMBRIEL")) {
      return kSkip;
    }
    return WEXITSTATUS(status) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
  }
} // namespace

int main() {
  using namespace pollen;
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");

  std::string output;
  if (int status = readSchema(output); status != EXIT_SUCCESS) {
    return status;
  }
  const auto schema = nlohmann::json::parse(output, nullptr, false);
  if (!schema.contains("options") || !schema.at("options").is_array()) {
    std::println(stderr, "Invalid Umbriel configuration schema");
    return EXIT_FAILURE;
  }
  const auto unknown = umbriel::applySchema(schema.at("options"));
  for (const auto& id : unknown) {
    std::println(stderr, "{} does not match Umbriel", id);
  }
  return unknown.empty() ? EXIT_SUCCESS : EXIT_FAILURE;
}
