// Checks the catalog's compositor settings against `umbriel config schema --json`, so a renamed key, a narrower range
// or a dropped choice in Umbriel fails here instead of as an "unsupported value" at runtime.
#include "backends/umbriel/document.h"
#include "backends/umbriel/values.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"

#include <cstdio>
#include <cstdlib>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <vector>

namespace {
  using namespace pollen;
  using umbriel::Json;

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

  std::optional<double> number(const std::optional<ConfigValue>& value) {
    if (value && std::holds_alternative<int>(*value)) {
      return std::get<int>(*value);
    }
    if (value && std::holds_alternative<double>(*value)) {
      return std::get<double>(*value);
    }
    return std::nullopt;
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");

  const char* binary = std::getenv("UMBRIEL");
  const auto output = run(std::string(binary ? binary : "umbriel") + " config schema --json 2>/dev/null");
  const auto schema = Json::parse(output, nullptr, false);
  if (schema.is_discarded() || !schema.contains("options")) {
    std::println("umbriel config schema --json unavailable; set UMBRIEL to an Umbriel binary");
    return kSkip;
  }
  std::map<std::string, Json, std::less<>> options;
  for (const auto& option : schema.at("options")) {
    options.emplace(option.at("path").get<std::string>(), option);
  }

  std::vector<std::string> failures;
  const auto fail = [&](const Setting& field, std::string message) {
    failures.push_back(field.id + ": " + std::move(message));
  };
  for (const auto& field : settings()) {
    if (!field.globalOverride()) {
      continue;
    }
    auto it = options.find(field.id);
    if (it == options.end() && field.umbriel.scalarParent) {
      it = options.find(field.id.substr(0, field.id.rfind('.')));
    }
    if (it == options.end()) {
      fail(field, "not in Umbriel's schema");
      continue;
    }
    const auto& option = it->second;

    // Umbriel's default must decode, or a fresh config shows the control as unsupported.
    if (option.contains("default")) {
      Json document = Json::object();
      umbriel::patch(document, it->first, option.at("default"));
      const auto read = umbriel::readValue(document, field.id, field);
      if (!read) {
        fail(field, "default " + option.at("default").dump() + " unreadable: " + read.error());
      } else if (*read && !umbriel::displayValue(field, **read)) {
        fail(field, "default " + option.at("default").dump() + " outside the catalog's control");
      }
    }

    // Every value the control can write must be one Umbriel accepts.
    if (option.contains("min") || option.contains("max")) {
      for (const int bound : {field.minimum, field.maximum}) {
        const auto value = field.control == Control::OptionalStepper ? Value(std::optional(bound)) : Value(bound);
        const auto n = number(umbriel::configValue(field, value));
        if (!n) {
          continue;
        }
        if ((option.contains("min") && *n < option.at("min").get<double>())
            || (option.contains("max") && *n > option.at("max").get<double>())) {
          fail(
              field,
              std::format(
                  "writes {} outside Umbriel's {}..{}", *n, option.value("min", Json()).dump(),
                  option.value("max", Json()).dump()
              )
          );
        }
      }
    }
    if (option.contains("values") && field.control == Control::Choice && !field.acceptsCustom) {
      const auto& accepted = option.at("values");
      for (const auto& label : field.choices) {
        if (umbriel::inherits(field, label)) {
          continue;
        }
        const auto value = umbriel::configValue(field, label);
        if (value
            && std::holds_alternative<std::string>(*value)
            && std::ranges::find(accepted, Json(std::get<std::string>(*value))) == accepted.end()) {
          fail(
              field,
              "choice \"" + label + "\" writes \"" + std::get<std::string>(*value) + "\", not in " + accepted.dump()
          );
        }
      }
    }
  }
  for (const auto& failure : failures) {
    std::println(stderr, "{}", failure);
  }
  std::println(
      "{} catalog fields against Umbriel {}", failures.empty() ? "matched" : "mismatched",
      schema.value("revision", schema.value("version", Json())).dump()
  );
  return failures.empty() ? EXIT_SUCCESS : EXIT_FAILURE;
}
