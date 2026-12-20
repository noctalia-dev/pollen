#include "ipc/ipc_service.h"

#include "cli/help.h"
#include "core/log.h"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("ipc");
  constexpr char kCallerCwdSeparator = '\x1e';

  std::optional<std::string> parseCallerCwdPrefix(std::string& line) {
    const auto separator = line.find(kCallerCwdSeparator);
    if (separator == std::string::npos) {
      return std::nullopt;
    }

    std::string cwd = line.substr(0, separator);
    line.erase(0, separator + 1);
    if (cwd.empty()) {
      return std::nullopt;
    }

    std::error_code ec;
    const std::filesystem::path cwdPath(cwd);
    if (!cwdPath.is_absolute() || !std::filesystem::is_directory(cwdPath, ec) || ec) {
      return std::nullopt;
    }
    return cwd;
  }

} // namespace

IpcService::InvocationScope::InvocationScope(const IpcService& ipc, std::optional<IpcInvocationContext> context)
    : m_ipc(ipc), m_previous(std::move(ipc.m_invocationContext)) {
  m_ipc.m_invocationContext = std::move(context);
}

IpcService::InvocationScope::~InvocationScope() { m_ipc.m_invocationContext = std::move(m_previous); }

void IpcService::bind(const noctalia::cli::Command& command, Handler handler, HandlerOptions options) {
  const noctalia::cli::Command* spec = noctalia::cli::findMsgCommand(command.name);
  if (spec == nullptr) {
    kLog.error("cannot bind non-msg CLI command '{}'", command.name);
    return;
  }

  std::erase_if(m_handlers, [spec](const auto& entry) { return entry.first == spec->name; });
  m_handlers.emplace_back(
      spec->name,
      HandlerEntry{
          .fn = std::move(handler),
          .argsSpec = noctalia::cli::renderArgsSpec(*spec),
          .description = spec->summary,
          .actionEditorVisibility = options.actionEditorVisibility,
          .cycles = false,
      }
  );
}

void IpcService::bindCycle(const noctalia::cli::Command& command, Handler handler, HandlerOptions options) {
  bind(command, std::move(handler), options);
  const auto it =
      std::ranges::find_if(m_handlers, [&command](const auto& entry) { return entry.first == command.name; });
  if (it != m_handlers.end()) {
    it->second.cycles = true;
  }
}

bool IpcService::handlerCycles(std::string_view command) const noexcept {
  const auto it = std::ranges::find_if(m_handlers, [command](const auto& e) { return e.first == command; });
  return it != m_handlers.end() && it->second.cycles;
}

std::vector<IpcService::HandlerInfo> IpcService::handlers() const {
  std::vector<HandlerInfo> infos;
  infos.reserve(m_handlers.size());
  for (const auto& [command, entry] : m_handlers) {
    infos.push_back(
        HandlerInfo{
            .command = command,
            .args = entry.argsSpec,
            .description = entry.description,
            .actionEditorVisibility = entry.actionEditorVisibility,
            .cycles = entry.cycles,
        }
    );
  }
  std::ranges::sort(infos, {}, &HandlerInfo::command);
  return infos;
}

bool IpcService::hasHandler(std::string_view command) const noexcept {
  return std::ranges::any_of(m_handlers, [command](const auto& entry) { return entry.first == command; });
}

std::string IpcService::execute(const std::string& line) const {
  m_callerCwd.reset();

  std::string commandLine = line;
  if (auto cwd = parseCallerCwdPrefix(commandLine); cwd.has_value()) {
    m_callerCwd = std::move(*cwd);
  }

  std::string command;
  std::string args;
  const auto spacePos = commandLine.find(' ');
  if (spacePos == std::string::npos) {
    command = commandLine;
  } else {
    command = commandLine.substr(0, spacePos);
    args = commandLine.substr(spacePos + 1);
  }

  if (command == "--help" || command == "-h") {
    return buildHelp();
  }

  return executeParsed(command, args);
}

std::string IpcService::HandlerInfo::signature() const {
  std::string out(command);
  if (!args.empty()) {
    out += ' ';
    out += args;
  }
  return out;
}

std::string IpcService::buildHelp() const {
  auto infos = handlers();

  std::vector<std::string> signatures;
  signatures.reserve(infos.size());
  std::size_t maxSignature = 0;
  for (const auto& info : infos) {
    signatures.push_back(info.signature());
    maxSignature = std::max(maxSignature, signatures.back().size());
  }

  std::string out = "Usage: pollen-msg <command> [args]\n\nCommands:\n";
  for (std::size_t i = 0; i < infos.size(); ++i) {
    out += "  ";
    out += signatures[i];
    if (!infos[i].description.empty()) {
      out += std::string(maxSignature - signatures[i].size() + 2, ' ');
      out += infos[i].description;
    }
    out += '\n';
  }
  return out;
}

std::string IpcService::executeParsed(const std::string& command, const std::string& args) const {
  const auto it = std::ranges::find_if(m_handlers, [&command](const auto& e) { return e.first == command; });
  if (it == m_handlers.end()) {
    return "error: unknown command (try: pollen-msg --help)\n";
  }
  return it->second.fn(args);
}
