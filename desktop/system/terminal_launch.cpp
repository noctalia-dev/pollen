#include "system/terminal_launch.h"

#include "icons/desktop_entry.h"
#include "system/desktop_entry_launch.h"
#include "system/process/process.h"
#include "theme/qt_environment.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <string>
#include <utility>

namespace {

  namespace fs = std::filesystem;

  // xdg-terminal-exec checks desktop-specific preferences before the shared list.
  std::vector<fs::path> userLists() {
    const fs::path home = g_get_user_config_dir();
    std::vector<fs::path> lists;
    if (const char* current = g_getenv("XDG_CURRENT_DESKTOP")) {
      for (auto desktop : StringUtils::split(current, ':')) {
        if (!desktop.empty() && !desktop.contains('/')) {
          lists.push_back(home / (StringUtils::toLower(desktop) + "-xdg-terminals.list"));
        }
      }
    }
    lists.push_back(home / "xdg-terminals.list");
    return lists;
  }

  const DesktopEntry* terminalEntry(std::string_view id) {
    if (!id.ends_with(".desktop")
        || id.find_first_of("\r\n:/") != std::string_view::npos
        || (!g_ascii_isalnum(id.front()) && id.front() != '_')) {
      return nullptr;
    }
    id.remove_suffix(std::string_view(".desktop").size());
    const auto& entries = desktopEntries();
    auto it = std::ranges::find(entries, id, &DesktopEntry::id);
    return it != entries.end() && it->isTerminalEmulator() ? &*it : nullptr;
  }

  const DesktopEntry* configuredTerminal() {
    for (const auto& path : userLists()) {
      std::ifstream input(path);
      for (std::string line; std::getline(input, line);) {
        const auto id = StringUtils::trim(line);
        if (const auto* entry = terminalEntry(id.substr(0, id.find(':')))) {
          return entry;
        }
      }
    }
    return nullptr;
  }

  std::vector<std::string>
  discoverTerminal(const terminal_launch::Options& options, std::optional<std::string>& executionArgument) {
    if (!options.terminalCandidates.empty()) {
      for (const auto& candidate : options.terminalCandidates) {
        std::vector<std::string> terminal = StringUtils::splitExecWords(candidate, /*doubleQuoteEscapes=*/false);
        if (!terminal.empty() && process::commandExists(FileUtils::expandUserPath(terminal.front()).c_str())) {
          return terminal;
        }
      }
      return {};
    }
    if (!options.useSystemTerminalDiscovery) {
      return {};
    }

    if (const char* envTerminal = std::getenv("TERMINAL"); envTerminal != nullptr && envTerminal[0] != '\0') {
      std::vector<std::string> terminal = StringUtils::splitExecWords(envTerminal, /*doubleQuoteEscapes=*/false);
      if (!terminal.empty() && process::commandExists(FileUtils::expandUserPath(terminal.front()).c_str())) {
        return terminal;
      }
    }

    if (process::commandExists("xdg-terminal-exec")) {
      return {"xdg-terminal-exec"};
    }
    if (const auto* entry = configuredTerminal()) {
      auto prepared = desktop_entry_launch::prepareCommand(entry->exec, false);
      if (prepared && !prepared->args.empty() && process::commandExists(prepared->args.front().c_str())) {
        g_autoptr(GKeyFile) file = g_key_file_new();
        if (g_key_file_load_from_file(file, entry->path.c_str(), G_KEY_FILE_NONE, nullptr)) {
          g_autofree char* arg = g_key_file_get_string(file, G_KEY_FILE_DESKTOP_GROUP, "X-TerminalArgExec", nullptr);
          if (arg) {
            executionArgument = arg;
          }
        }
        return std::move(prepared->args);
      }
    }

    static constexpr std::array<std::string_view, 11> kTerminalCandidates = {
        "x-terminal-emulator", "ghostty", "kitty",  "alacritty", "wezterm", "foot", "konsole",
        "gnome-terminal",      "kgx",     "ptyxis", "xterm",
    };
    for (const auto candidate : kTerminalCandidates) {
      if (process::commandExists(candidate.data())) {
        return {std::string(candidate)};
      }
    }
    return {};
  }

  bool usesCommandSeparator(std::string_view terminal) {
    terminal = terminal.substr(terminal.rfind('/') + 1);
    return terminal == "xdg-terminal-exec" || terminal == "gnome-terminal" || terminal == "kgx" || terminal == "ptyxis";
  }

} // namespace

namespace terminal_launch {

  std::string preferred() {
    const auto* entry = configuredTerminal();
    return entry ? entry->id + ".desktop" : std::string{};
  }

  std::expected<void, std::string> setPreferred(std::string_view id) {
    checkDesktopEntryReload();
    if (!terminalEntry(id)) {
      return std::unexpected("unknown terminal desktop entry");
    }
    auto lists = userLists();
    for (const auto& path : lists) {
      g_autoptr(GFile) file = g_file_new_for_path(path.c_str());
      g_autoptr(GError) error = nullptr;
      g_autofree char* contents = nullptr;
      g_autofree char* etag = nullptr;
      gsize length = 0;
      if (!g_file_load_contents(file, nullptr, &contents, &length, &etag, &error)) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
          return std::unexpected(error->message);
        }
        if (path != lists.back()) {
          continue;
        }
        g_clear_error(&error);
        if (g_mkdir_with_parents(path.parent_path().c_str(), 0700) != 0) {
          return std::unexpected("cannot create the terminal preference directory");
        }
      }
      // Move just the chosen ID to the front. Preserve actions, comments, directives and fallbacks.
      std::string updated = std::string(id) + '\n';
      std::string_view remaining(contents ? contents : "", length);
      while (!remaining.empty()) {
        const auto end = remaining.find('\n');
        const auto line = remaining.substr(0, end == std::string_view::npos ? remaining.size() : end + 1);
        if (StringUtils::trim(line) != id) {
          updated += line;
        }
        remaining.remove_prefix(line.size());
      }
      if (!g_file_replace_contents(
              file, updated.data(), updated.size(), etag, false, G_FILE_CREATE_PRIVATE, nullptr, nullptr, &error
          )) {
        return std::unexpected(error->message);
      }
      return {};
    }
    return std::unexpected("missing terminal preference path");
  }

  std::optional<std::vector<std::string>> prepareCommand(std::string_view command, const Options& options) {
    if (command.empty()) {
      return std::nullopt;
    }

    std::optional<std::string> executionArgument;
    auto terminal = discoverTerminal(options, executionArgument);
    if (terminal.empty()) {
      return std::nullopt;
    }

    if (terminal.front().contains('/')) {
      terminal.front() = FileUtils::expandUserPath(terminal.front()).string();
    }

    const auto argument = executionArgument.value_or(usesCommandSeparator(terminal.front()) ? "--" : "-e");
    if (!argument.empty()) {
      terminal.push_back(argument);
    }
    terminal.emplace_back("sh");
    terminal.emplace_back("-lc");
    terminal.emplace_back(command);
    return terminal;
  }

  bool launch(std::string_view command, const Options& options) {
    auto prepared = prepareCommand(command, options);
    return prepared.has_value()
        && process::runAsync(*prepared, std::string{}, {}, pollen::desktop::theme::qtLaunchEnvironment());
  }

} // namespace terminal_launch
