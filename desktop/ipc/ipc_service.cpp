#include "ipc/ipc_service.h"

#include <filesystem>
#include <utility>
#include <vector>

using nlohmann::json;

void IpcService::bind(const pollen::desktop::cli::Command& command, Handler handler) {
  m_handlers.emplace(command.name, CommandHandler{command, std::move(handler)});
}

void IpcService::bindCycle(const pollen::desktop::cli::Command& command, Handler handler) {
  m_handlers.emplace(command.name, CommandHandler{command, std::move(handler), true});
}

void IpcService::bindRequest(std::string_view name, RequestHandler handler) {
  m_handlers.emplace(name, std::move(handler));
}

bool IpcService::hasHandler(std::string_view command) const noexcept { return m_handlers.contains(command); }

bool IpcService::handlerCycles(std::string_view command) const noexcept {
  const auto it = m_handlers.find(command);
  const auto* handler = it == m_handlers.end() ? nullptr : std::get_if<CommandHandler>(&it->second);
  return handler && handler->cycles;
}

IpcService::Result IpcService::dispatch(const json& request) {
  const auto cmd = request.find("cmd");
  if (cmd == request.end() || !cmd->is_string()) {
    return std::unexpected("missing or invalid 'cmd'");
  }
  const auto& name = cmd->get_ref<const std::string&>();
  const auto it = m_handlers.find(name);
  if (it == m_handlers.end()) {
    return std::unexpected("unknown command: " + name);
  }
  std::vector<std::string_view> args;
  if (const auto values = request.find("args"); values != request.end()) {
    if (!values->is_array()) {
      return std::unexpected("'args' must be an array of strings");
    }
    args.reserve(values->size());
    for (const auto& value : *values) {
      if (!value.is_string() || value.get_ref<const std::string&>().contains('\0')) {
        return std::unexpected("invalid argument: expected a string without NUL");
      }
      args.emplace_back(value.get_ref<const std::string&>());
    }
  }
  if (auto* handler = std::get_if<RequestHandler>(&it->second)) {
    if (!args.empty()) {
      return std::unexpected(name + " takes no positional arguments");
    }
    return (*handler)(request);
  }
  std::optional<std::string_view> cwd;
  if (const auto dir = request.find("cwd"); dir != request.end()) {
    if (!dir->is_string()) {
      return std::unexpected("invalid 'cwd'");
    }
    const auto& path = dir->get_ref<const std::string&>();
    std::error_code ec;
    if (!path.starts_with('/') || path.contains('\0') || !std::filesystem::is_directory(path, ec)) {
      return std::unexpected("'cwd' must be an absolute directory");
    }
    cwd = path;
  }
  return run(std::get<CommandHandler>(it->second), args, cwd, std::nullopt);
}

IpcService::Result
IpcService::invoke(std::string_view command, std::span<const std::string_view> args, IpcInvocationContext context) {
  const auto it = m_handlers.find(command);
  const auto* handler = it == m_handlers.end() ? nullptr : std::get_if<CommandHandler>(&it->second);
  if (!handler) {
    return std::unexpected("unknown command: " + std::string(command));
  }
  return run(*handler, args, std::nullopt, std::move(context));
}

IpcService::Result IpcService::run(
    const CommandHandler& handler, std::span<const std::string_view> args, std::optional<std::string_view> cwd,
    std::optional<IpcInvocationContext> context
) {
  auto parsed = pollen::desktop::cli::parseArgs(handler.spec, args);
  if (!parsed) {
    return std::unexpected(std::move(parsed.error()));
  }
  if (parsed->helpRequested) {
    return std::unexpected("use pollen-msg " + std::string(handler.spec.name) + " --help");
  }
  // A handler can invoke another command before it returns.
  struct Restore {
    IpcService& service;
    std::optional<std::string_view> cwd;
    std::optional<IpcInvocationContext> context;
    ~Restore() {
      service.m_callerCwd = cwd;
      service.m_invocationContext = std::move(context);
    }
  } restore{*this, std::exchange(m_callerCwd, cwd), std::exchange(m_invocationContext, std::move(context))};
  return handler.fn(*parsed);
}
