#include "cli/completions.h"

#include "cli/parse.h"
#include "cli/schema_msg.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/plugin_id.h"

#include <algorithm>
#include <chrono>
#include <print>
#include <utility>

namespace pollen::desktop::cli {
  namespace {

    void offer(
        std::string_view partial, std::string_view value, std::string_view description = {},
        std::string_view prefix = {}
    ) {
      constexpr std::string_view separators{"\t\r\n\0", 4};
      if (value.empty() || !value.starts_with(partial) || value.find_first_of(separators) != value.npos) {
        return;
      }
      if (description.empty() || description.find_first_of(separators) != description.npos) {
        std::println("{}{}", prefix, value);
      } else {
        std::println("{}{}\t{}", prefix, value, description);
      }
    }

    void completePlugins(Completion kind, std::string_view partial) {
      if (partial.contains(':')) {
        return;
      }
      const auto socket = ipc::socketPath();
      if (socket.empty()) {
        return;
      }
      // A missing or stalled desktop must not hold up Tab (desktop-ipc-config).
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
      const auto plugins = ipc::command(socket, msg::pluginList.name, {}, {}, deadline);
      if (!plugins || !plugins->is_array()) {
        return;
      }
      for (const auto& plugin : *plugins) {
        const auto id = plugin.find("id");
        const auto enabled = plugin.find("enabled");
        if (id == plugin.end()
            || !id->is_string()
            || enabled == plugin.end()
            || !enabled->is_boolean()
            || enabled->get<bool>() != (kind != Completion::DisabledPlugins)) {
          continue;
        }
        const auto& name = id->get_ref<const std::string&>();
        if (name.starts_with(partial) && ipc::isValidPluginId(name)) {
          std::println("{}{}", name, kind == Completion::PluginPrefix ? ":" : "");
        }
      }
    }

    int completeValue(const auto& spec, std::string_view partial, std::string_view prefix = {}) {
      switch (spec.completion) {
      case Completion::None:
        for (const auto choice : spec.choices) {
          offer(partial, choice, {}, prefix);
        }
        return 0;
      case Completion::Path:
        return 2;
      case Completion::Command:
        return 3;
      case Completion::DisabledPlugins:
      case Completion::EnabledPlugins:
      case Completion::PluginPrefix:
        completePlugins(spec.completion, partial);
        return 0;
      }
      std::unreachable();
    }

  } // namespace

  int completeWords(std::span<const std::string_view> words) {
    const auto partial = words.empty() ? std::string_view{} : words.back();
    const auto consumed = words.empty() ? words : words.first(words.size() - 1);
    const auto scan = scanArgs(kMsgCmd, consumed);
    if (!scan || scan->parsed.helpRequested) {
      return 0;
    }
    const auto& command = *scan->command;
    if (scan->pending) {
      return completeValue(*scan->pending, partial);
    }
    if (scan->options && partial.starts_with('-')) {
      const auto equals = partial.find('=');
      if (partial.starts_with("--") && equals != partial.npos) {
        const auto flag = std::ranges::find(command.flags, partial.substr(0, equals), &Flag::longName);
        if (flag != command.flags.end() && !flag->valueName.empty()) {
          return completeValue(*flag, partial.substr(equals + 1), partial.substr(0, equals + 1));
        }
        return 0;
      }
      for (const auto& flag : command.flags) {
        if (flag.repeatable || !scan->parsed.has(canonicalName(flag))) {
          offer(partial, flag.shortName, flag.description);
          offer(partial, flag.longName, flag.description);
        }
      }
      if (consumed.size() == scan->first) {
        offer(partial, "-h", "Show this help message");
        offer(partial, "--help", "Show this help message");
      }
      return 0;
    }
    if (!command.subcommands.empty()) {
      for (const auto& child : command.subcommands) {
        if (!child.hidden) {
          offer(partial, child.name, child.summary);
        }
      }
      return 0;
    }

    auto remaining = scan->parsed.positionals.size() - scan->first + 1;
    auto required = static_cast<std::size_t>(std::ranges::count(command.positionals, true, &Positional::required));
    for (const auto& positional : command.positionals) {
      if (skipOptional(positional, remaining, required)) {
        continue;
      }
      if (remaining == 1 || positional.variadic || positional.joinRemaining) {
        return completeValue(positional, partial);
      }
      --remaining;
      if (positional.required) {
        --required;
      }
    }
    return 0;
  }

} // namespace pollen::desktop::cli
