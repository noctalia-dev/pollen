#include "cli/help.h"
#include "cli/schema_msg.h"
#include "ipc/ipc_client.h"
#include "util/string_utils.h"

#include <cstdio>
#include <nlohmann/json.hpp>
#include <print>
#include <string>
#include <string_view>

namespace cli = noctalia::cli;

int main(int argc, char* argv[]) {
  if (argc < 2) {
    std::fputs("error: pollen-msg requires a command (try: pollen-msg --help)\n", stderr);
    return 1;
  }

  const std::string_view command = argv[1];
  if (command == "--help" || command == "-h") {
    std::print("{}", cli::renderHelp(cli::kMsgCmd, "pollen-msg"));
    return 0;
  }
  if (argc >= 3 && (std::string_view(argv[argc - 1]) == "--help" || std::string_view(argv[argc - 1]) == "-h")) {
    if (const cli::Command* spec = cli::findMsgCommand(command); spec != nullptr) {
      std::print("{}", cli::renderHelp(*spec, "pollen-msg " + std::string(command)));
      return 0;
    }
  }

  // `notification-show <summary> <body...>` travels as a JSON payload so the body may hold spaces.
  if (command == "notification-show" && argc >= 4) {
    std::string body(argv[3]);
    for (int i = 4; i < argc; ++i) {
      body += ' ';
      body += argv[i];
    }
    const nlohmann::json payload = {{"summary", std::string(argv[2])}, {"body", std::move(body)}};
    return IpcClient::send(std::string(command) + " " + payload.dump());
  }

  // Commands with flags are re-split by the shell-word parser, so arguments that would not
  // survive whitespace splitting are quoted; plain tokens go out unchanged.
  const cli::Command* spec = cli::findMsgCommand(command);
  const bool quoteArgs = spec != nullptr && !spec->flags.empty();
  std::string cmd(command);
  for (int i = 2; i < argc; ++i) {
    const std::string_view arg = argv[i];
    cmd += ' ';
    if (quoteArgs && (arg.empty() || arg.find_first_of(" \t\n\r'\"\\") != std::string_view::npos)) {
      cmd += StringUtils::shellQuote(arg);
    } else {
      cmd += arg;
    }
  }
  return IpcClient::send(cmd);
}
