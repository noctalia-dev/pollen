#include "cli/completions.h"

#include "cli/parse.h"

#include <algorithm>
#include <print>
#include <utility>
#include <vector>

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

    int completeValue(
        PluginCompleter completePlugins, const auto& spec, std::string_view partial, std::string_view prefix = {}
    ) {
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
        if (completePlugins) {
          completePlugins(spec.completion, partial);
        }
        return 0;
      }
      std::unreachable();
    }

  } // namespace

  int completeWords(const Command& root, std::span<char* const> args, PluginCompleter completePlugins) {
    const std::vector<std::string_view> storage(args.begin(), args.end());
    const std::span<const std::string_view> words(storage);
    const auto partial = words.empty() ? std::string_view{} : words.back();
    const auto consumed = words.empty() ? words : words.first(words.size() - 1);
    const auto scan = scanArgs(root, consumed);
    if (!scan || scan->parsed.helpRequested) {
      return 0;
    }
    const auto& command = *scan->command;
    if (scan->pending) {
      return completeValue(completePlugins, *scan->pending, partial);
    }
    if (scan->options && partial.starts_with('-')) {
      const auto equals = partial.find('=');
      if (partial.starts_with("--") && equals != partial.npos) {
        const auto flag = std::ranges::find(command.flags, partial.substr(0, equals), &Flag::longName);
        if (flag != command.flags.end() && !flag->valueName.empty()) {
          return completeValue(completePlugins, *flag, partial.substr(equals + 1), partial.substr(0, equals + 1));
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
        return completeValue(completePlugins, positional, partial);
      }
      --remaining;
      if (positional.required) {
        --required;
      }
    }
    return 0;
  }

} // namespace pollen::desktop::cli
