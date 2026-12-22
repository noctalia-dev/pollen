#include "cli/completions.h"
#include "cli/help.h"
#include "cli/schema_msg.h"
#include "msg/dmenu.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/plugin_id.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <print>
#include <string_view>
#include <vector>

namespace cli = pollen::desktop::cli;
namespace ipc = pollen::desktop::ipc;

namespace {
  void completePlugins(cli::Completion kind, std::string_view partial) {
    if (partial.contains(':')) {
      return;
    }
    const auto socket = ipc::socketPath();
    if (socket.empty()) {
      return;
    }
    // A missing or stalled desktop must not hold up Tab (desktop-ipc-config).
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
    const auto plugins = ipc::command(socket, cli::msg::pluginList.name, {}, {}, deadline);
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
          || enabled->get<bool>() != (kind != cli::Completion::DisabledPlugins)) {
        continue;
      }
      const auto& name = id->get_ref<const std::string&>();
      if (name.starts_with(partial) && ipc::isValidPluginId(name)) {
        std::println("{}{}", name, kind == cli::Completion::PluginPrefix ? ":" : "");
      }
    }
  }
} // namespace

int main(int argc, char* argv[]) {
  if (argc >= 2 && std::string_view(argv[1]) == "complete") {
    if (argc < 3 || std::string_view(argv[2]) != "--") {
      return 1;
    }
    return cli::completeWords(cli::kMsgCmd, {argv + 3, argv + argc}, completePlugins);
  }

  const auto help = [](std::string_view token) { return token == "--help" || token == "-h"; };
  if (argc < 2 || help(argv[1])) {
    std::print(argc < 2 ? stderr : stdout, "{}", cli::renderHelp(cli::kMsgCmd, "pollen-msg"));
    return argc < 2 ? 1 : 0;
  }
  const auto* spec = cli::findMsgCommand(argv[1]);
  if (!spec) {
    std::println(stderr, "error: unknown command '{}' (try: pollen-msg --help)", argv[1]);
    return 1;
  }
  if (argc > 2 && help(argv[argc - 1])) {
    std::string path = "pollen-msg " + std::string(spec->name);
    int i = 2;
    for (; i < argc - 1; ++i) {
      const auto child = std::ranges::find(spec->subcommands, std::string_view(argv[i]), &cli::Command::name);
      if (child == spec->subcommands.end()) {
        break;
      }
      spec = &*child;
      path += ' ';
      path += spec->name;
    }
    if (i == argc - 1) {
      std::print("{}", cli::renderHelp(*spec, path));
      return 0;
    }
  }

  if (spec->name == cli::msg::dmenu.name) {
    return runDmenu(argc, argv);
  }

  const auto socket = ipc::socketPath();
  if (socket.empty()) {
    std::println(stderr, "error: XDG_RUNTIME_DIR is not set");
    return 1;
  }
  const std::vector<std::string_view> args(argv + 2, argv + argc);
  std::error_code ec;
  const auto cwd = std::filesystem::current_path(ec);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  auto reply = ipc::command(socket, argv[1], args, cwd.native(), deadline);
  if (!reply) {
    std::println(stderr, "error: {}", reply.error());
    return 1;
  }
  if (reply->is_string()) {
    std::println("{}", reply->get_ref<const std::string&>());
  } else if (!reply->is_null()) {
    std::println("{}", reply->dump());
  }
}
