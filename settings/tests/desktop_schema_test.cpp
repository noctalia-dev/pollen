#include "backends/desktop/store.h"
#include "model/model.h"
#include "test_check.h"

#include <cstdio>
#include <filesystem>

using namespace pollen;

// The desktop IPC test owns the temporary server. Never use the session socket.
int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  const std::filesystem::path dir(argv[1]);
  const auto socket = (dir / "pollen-desktop.sock").string();
  ::setenv("POLLEN_DESKTOP_SOCKET", socket.c_str(), 1);
  desktop::Store store(socket);
  TEST_CHECK(store.dump().value().at("overrides_path") == (dir / "state/pollen/pollen.toml").string());
  Model model;
  TEST_CHECK(store.load(model));
  // Exercise bounds and choices in batches, checking the daemon's effective values after normalization.
  for (std::size_t pass = 0;; ++pass) {
    Values expected;
    for (const auto& field : settings()) {
      if (!field.usesDesktop()) {
        continue;
      }
      Value value;
      if (!field.choices.empty()) {
        if (pass >= field.choices.size()) {
          continue;
        }
        value = field.choices[pass];
      } else if (pass >= 2) {
        continue;
      } else if (std::holds_alternative<bool>(field.initial)) {
        value = pass == 0;
      } else if (std::holds_alternative<int>(field.initial)) {
        value = pass == 0 ? field.minimum : field.maximum;
      } else {
        value = pass == 0 ? std::string("Sans") : std::string{};
      }
      TEST_CHECK(model.set(field, value));
      expected.emplace(field.id, std::move(value));
    }
    if (expected.empty()) {
      break;
    }
    auto saved = store.save(model);
    if (!saved) {
      std::fprintf(stderr, "%s\n", saved.error().c_str());
    }
    TEST_CHECK(saved);
    Model reopened;
    TEST_CHECK(store.load(reopened));
    for (const auto& [key, value] : expected) {
      if (reopened.get(key) != value) {
        std::fprintf(stderr, "Desktop schema mismatch: %s\n", key.c_str());
      }
      TEST_CHECK(reopened.get(key) == value);
    }
  }
}
