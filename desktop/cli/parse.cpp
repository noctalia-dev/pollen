#include "cli/parse.h"

#include "cli/help.h"

#include <algorithm>
#include <print>

namespace pollen::desktop::cli {

  namespace {

    const Flag* findFlag(const Command& command, std::string_view spelling) {
      const auto it = std::ranges::find_if(command.flags, [spelling](const Flag& flag) {
        return spelling == flag.longName || spelling == flag.shortName;
      });
      return it == command.flags.end() ? nullptr : &*it;
    }

    bool isChoice(std::span<const std::string_view> choices, std::string_view value) {
      return choices.empty() || std::ranges::find(choices, value) != choices.end();
    }

    std::string
    choiceError(std::string_view value, std::string_view valueName, std::span<const std::string_view> choices) {
      std::string message = "invalid value '";
      message.append(value);
      message.append("' for ");
      message.append(valueName);
      message.append(" (expected ");
      for (std::size_t i = 0; i < choices.size(); ++i) {
        if (i != 0) {
          message.append(", ");
        }
        message.append(choices[i]);
      }
      message.push_back(')');
      return message;
    }

  } // namespace

  bool ParsedArgs::has(std::string_view name) const {
    return std::ranges::any_of(flagValues, [name](const auto& entry) { return canonicalName(*entry.first) == name; });
  }

  std::string_view ParsedArgs::value(std::string_view name) const {
    const auto it = std::ranges::find_if(flagValues.rbegin(), flagValues.rend(), [name](const auto& entry) {
      return canonicalName(*entry.first) == name;
    });
    return it == flagValues.rend() ? std::string_view{} : it->second;
  }

  std::string_view ParsedArgs::valueOr(std::string_view name, std::string_view defaultValue) const {
    const auto it = std::ranges::find_if(flagValues.rbegin(), flagValues.rend(), [name](const auto& entry) {
      return canonicalName(*entry.first) == name;
    });
    return it == flagValues.rend() ? defaultValue : it->second;
  }

  std::vector<std::string_view> ParsedArgs::values(std::string_view name) const {
    std::vector<std::string_view> result;
    for (const auto& [flag, flagValue] : flagValues) {
      if (canonicalName(*flag) == name) {
        result.push_back(flagValue);
      }
    }
    return result;
  }

  std::expected<ArgScan, std::string> scanArgs(const Command& root, std::span<const std::string_view> args) {
    ArgScan scan{.command = &root};
    auto& result = scan.parsed;
    auto& current = scan.command;
    while (!current->subcommands.empty() && !args.empty()) {
      const auto child = std::ranges::find(current->subcommands, args.front(), &Command::name);
      if (child == current->subcommands.end()) {
        return std::unexpected("unknown subcommand: " + std::string(args.front()));
      }
      current = &*child;
      result.positionals.push_back(args.front());
      args = args.subspan(1);
    }
    const auto& command = *current;
    scan.first = result.positionals.size();

    for (std::size_t i = 0; i < args.size(); ++i) {
      const std::string_view token{args[i]};
      if (scan.options && token == "--") {
        scan.options = false;
        continue;
      }
      if (scan.options && (token == "-h" || token == "--help")) {
        result.helpRequested = true;
        return scan;
      }

      const Flag* flag = nullptr;
      std::string_view inlineValue;
      bool hasInlineValue = false;
      if (scan.options && !command.flags.empty() && token.size() > 1 && token.front() == '-') {
        flag = findFlag(command, token);
        if (flag == nullptr && token.starts_with("--")) {
          const std::size_t equals = token.find('=');
          if (equals != std::string_view::npos) {
            const std::string_view spelling = token.substr(0, equals);
            const Flag* candidate = findFlag(command, spelling);
            if (candidate != nullptr && !candidate->valueName.empty()) {
              flag = candidate;
              inlineValue = token.substr(equals + 1);
              hasInlineValue = true;
            }
          }
        }

        if (flag == nullptr) {
          return std::unexpected("unknown argument: " + std::string(token));
        }

        std::string_view flagValue = "1";
        if (!flag->valueName.empty()) {
          if (hasInlineValue) {
            flagValue = inlineValue;
          } else {
            if (i + 1 >= args.size()) {
              scan.pending = flag;
              return scan;
            }
            flagValue = args[++i];
          }
          if (!isChoice(flag->choices, flagValue)) {
            return std::unexpected(choiceError(flagValue, flag->valueName, flag->choices));
          }
        }

        if (!flag->repeatable) {
          std::erase_if(result.flagValues, [flag](const auto& entry) { return entry.first == flag; });
        }
        result.flagValues.emplace_back(flag, flagValue);
        continue;
      }

      result.positionals.push_back(token);
    }

    return scan;
  }

  std::expected<ParsedArgs, std::string> parseArgs(const Command& root, std::span<const std::string_view> args) {
    auto scan = scanArgs(root, args);
    if (!scan) {
      return std::unexpected(std::move(scan.error()));
    }
    const auto& command = *scan->command;
    if (!command.subcommands.empty()) {
      return std::unexpected("missing subcommand for " + std::string(command.name));
    }
    if (scan->pending) {
      return std::unexpected(std::string(args.back()) + " requires a value");
    }
    auto result = std::move(scan->parsed);
    if (result.helpRequested) {
      return result;
    }
    auto index = scan->first;
    auto required = static_cast<std::size_t>(std::ranges::count(command.positionals, true, &Positional::required));
    for (const auto& positional : command.positionals) {
      if (skipOptional(positional, result.positionals.size() - index, required)) {
        continue;
      }
      if (index == result.positionals.size()) {
        return std::unexpected("missing required argument <" + std::string(positional.name) + ">");
      }
      if (positional.required) {
        --required;
      }
      if (positional.joinRemaining) {
        result.joinedRemaining = result.positionals[index];
        for (auto i = index + 1; i < result.positionals.size(); ++i) {
          result.joinedRemaining.push_back(' ');
          result.joinedRemaining.append(result.positionals[i]);
        }
        result.positionals.resize(index);
        break;
      }
      do {
        const auto token = result.positionals[index++];
        if (!isChoice(positional.choices, token)) {
          return std::unexpected(choiceError(token, "<" + std::string(positional.name) + ">", positional.choices));
        }
      } while (positional.variadic && index < result.positionals.size());
    }
    if (index < result.positionals.size()) {
      return std::unexpected("unexpected argument: " + std::string(result.positionals[index]));
    }
    for (const Flag& flag : command.flags) {
      if (flag.required && !result.has(canonicalName(flag))) {
        return std::unexpected("missing required flag " + std::string(canonicalName(flag)));
      }
    }

    return result;
  }

  std::optional<ParsedArgs> parseOrReport(const Command& command, std::string_view path, std::span<char* const> args) {
    const std::vector<std::string_view> words(args.begin(), args.end());
    auto parsed = parseArgs(command, words);
    if (!parsed) {
      std::println(stderr, "error: {}", parsed.error());
      std::println(stderr, "Run '{} --help' for usage.", path);
      return std::nullopt;
    }
    if (parsed->helpRequested) {
      std::print("{}", renderHelp(command, path));
    }
    return std::move(*parsed);
  }

} // namespace pollen::desktop::cli
