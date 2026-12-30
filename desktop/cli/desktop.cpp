#include "cli/desktop.h"

#include "app/build_info.h"
#include "app/settings_launcher.h"
#include "cli/completions.h"
#include "cli/help.h"
#include "cli/parse.h"
#include "cli/schema_desktop.h"
#include "config/config_export.h"
#include "config/config_merge.h"
#include "config/config_parse.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "system/process/gio_launch.h"
#include "system/xdg_autostart.h"
#include "theme/app_theme_sync.h"
#include "theme/qt_environment.h"
#include "util/file_utils.h"

#include <algorithm>
#include <iostream>
#include <print>

namespace pollen::desktop::cli {
  namespace {
    bool reportDiagnostics(const config::schema::Diagnostics& diagnostics, bool validate) {
      for (const auto& entry : diagnostics.entries) {
        const bool error = entry.severity == config::schema::Diagnostics::Severity::Error;
        std::println(stderr, "{}: {}", error ? "error" : "warning", entry.describe());
      }
      if (diagnostics.hasErrors()) {
        return false;
      }
      if (validate) {
        const auto count = diagnostics.entries.size();
        if (count == 0) {
          std::println("Configuration is valid.");
        } else {
          std::println("Configuration is valid with {} warning{}.", count, count == 1 ? "" : "s");
        }
      }
      return true;
    }

    int runConfig(const Command& command, const ParsedArgs& args) {
      if (!args.positionals.empty()) {
        return reportDiagnostics(config::validateConfigFile(args.positionals.front()), true) ? 0 : 1;
      }
      auto overrides = FileUtils::stateDir();
      if (!overrides.empty()) {
        overrides += config::kOverridesSuffix;
      }
      const auto sources = config::validateConfigSources(FileUtils::configDir(), config::systemConfigDirs(), overrides);
      if (!reportDiagnostics(sources.diagnostics, command.name == "validate")) {
        return 1;
      }
      Config effective{};
      config::parseConfigTable(sources.merged, effective, false, false);
      if (command.name == "export") {
        const auto table = config_export::serialize(effective);
        std::cout
            << toml::
                   toml_formatter{table, toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings}
            << std::endl;
        if (!std::cout) {
          std::println(stderr, "error: failed to write configuration");
          return 1;
        }
      }
      return 0;
    }
  } // namespace

  int runDesktopCommand(std::span<char* const> args) {
    const std::string_view first = args.front();
    if (first == process::gio::kOption) {
      return process::gio::runScoped(args.subspan(1));
    }
    if (args.size() == 1 && first == "--session-autostart") {
      launchXdgAutostart();
      return 0;
    }
    // Private login step. Startup apps can run before the first Desktop frame.
    if (args.size() == 1 && first == "--session-appearance") {
      ConfigService config;
      SettingsLauncher::prepareWelcome(config);
      theme::GtkThemeSync gtk(config);
      theme::QtColorScheme qt(config);
      qt.prepareLogin();
      theme::applyAppStyles(config, gtk, qt);
      gtk.applyColorScheme(enumToKey(kThemeModes, config.config().theme.mode));
      g_settings_sync();
      for (const auto& entry : theme::qtLaunchEnvironment()) {
        std::println("{}={}", entry.name, *entry.value);
      }
      return 0;
    }
    if (args.size() == 1
        && (first == kVersionFlag.shortName
            || first == kVersionFlag.longName
            || first == kUpperVersionFlag.shortName)) {
      std::println("{} {}", kDesktopCmd.name, build_info::displayVersion());
      return 0;
    }
    if (first == "complete") {
      return args.size() >= 2 && std::string_view(args[1]) == "--" ? completeWords(kDesktopCmd, args.subspan(2)) : 1;
    }
    const Command* command = &kDesktopCmd;
    std::string path(command->name);
    while (!command->subcommands.empty()) {
      const std::string_view token = args.empty() ? "" : args.front();
      const auto child = std::ranges::find(command->subcommands, token, &Command::name);
      if (child == command->subcommands.end()) {
        const bool help = token == "-h" || token == "--help";
        std::print(help ? stdout : stderr, "{}", renderHelp(*command, path));
        return help ? 0 : 1;
      }
      command = &*child;
      path += ' ';
      path += command->name;
      args = args.subspan(1);
    }
    const auto parsed = parseOrReport(*command, path, args);
    if (!parsed || parsed->helpRequested) {
      return parsed ? 0 : 1;
    }
    if (!parsed->positionals.empty()
        && parsed->positionals.front().starts_with('-')
        && std::string_view(args.front()) != "--") {
      std::println(stderr, "error: unknown argument: {}", parsed->positionals.front());
      return 1;
    }
    try {
      return runConfig(*command, *parsed);
    } catch (const std::exception& e) {
      std::println(stderr, "error: {}", e.what());
      return 1;
    }
  }
} // namespace pollen::desktop::cli
