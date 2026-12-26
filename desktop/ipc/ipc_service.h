#pragma once

#include "cli/parse.h"
#include "cli/schema_msg.h"
#include "ipc/ipc_invocation_context.h"

#include <expected>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>

class IpcService {
public:
  using Args = pollen::desktop::cli::ParsedArgs;
  using Result = std::expected<nlohmann::json, std::string>;
  using Handler = std::function<Result(const Args&)>;
  using RequestHandler = std::function<Result(const nlohmann::json&)>;

  void bind(const pollen::desktop::cli::Command& command, Handler handler);
  // Scroll gestures run a cycling command once per flick instead of once per notch. Commands that
  // walk a visible list and stop at its ends (workspaces, dock items) use bind() to follow every notch.
  void bindCycle(const pollen::desktop::cli::Command& command, Handler handler);
  void bindRequest(std::string_view name, RequestHandler handler);
  bool hasHandler(std::string_view command) const noexcept;
  bool handlerCycles(std::string_view command) const noexcept;

  Result dispatch(const nlohmann::json& request);
  Result invoke(std::string_view command, std::span<const std::string_view> args, IpcInvocationContext context);

  const std::optional<std::string_view>& callerCwd() const noexcept { return m_callerCwd; }
  const std::optional<IpcInvocationContext>& invocationContext() const noexcept { return m_invocationContext; }

private:
  struct CommandHandler {
    const pollen::desktop::cli::Command& spec;
    Handler fn;
    bool cycles = false;
  };
  Result
  run(const CommandHandler& handler, std::span<const std::string_view> args, std::optional<std::string_view> cwd,
      std::optional<IpcInvocationContext> context);

  std::unordered_map<std::string_view, std::variant<CommandHandler, RequestHandler>> m_handlers;
  std::optional<std::string_view> m_callerCwd;
  std::optional<IpcInvocationContext> m_invocationContext;
};
