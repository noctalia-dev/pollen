#pragma once

#include "scripting/api/api_module_context.h"
#include "scripting/api/callback_refs.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace process {
  struct RunResult;
}

namespace scripting {

  // Running commands and looking at running processes. Every runStream child is terminated with this module, so
  // reloading a script or removing its widget does not leak the subprocess.
  class ProcessApi {
  public:
    // The handlers run on the thread that waited for the result.
    using CommandResultHandler = std::function<void(std::uint64_t hostId, int callbackRef, process::RunResult result)>;
    using MatchResultHandler = std::function<void(std::uint64_t hostId, int callbackRef, bool matched)>;
    using StreamLineHandler = std::function<void(std::uint64_t hostId, int callbackRef, std::string line)>;
    using StreamExitHandler = std::function<void(std::uint64_t hostId, int callbackRef)>;

    explicit ProcessApi(ApiModuleContext& context) : m_context(context) {}
    ~ProcessApi();

    ProcessApi(const ProcessApi&) = delete;
    ProcessApi& operator=(const ProcessApi&) = delete;

    void bindTo(lua_State* L);
    void setCommandResultHandler(CommandResultHandler handler) { m_commandResultHandler = std::move(handler); }
    void setMatchResultHandler(MatchResultHandler handler) { m_matchResultHandler = std::move(handler); }
    void setStreamLineHandler(StreamLineHandler handler) { m_streamLineHandler = std::move(handler); }
    void setStreamExitHandler(StreamExitHandler handler) { m_streamExitHandler = std::move(handler); }

    [[nodiscard]] bool startCommand(std::vector<std::string> args, int callbackRef, std::chrono::milliseconds timeout);
    [[nodiscard]] bool startMatch(std::vector<std::string> needles, int callbackRef);
    [[nodiscard]] bool startStream(std::string command, int callbackRef);

    bool hasCommandCallback(int callbackRef) const { return m_commands.contains(callbackRef); }
    bool callCommandCallback(int callbackRef, const process::RunResult& result, std::chrono::milliseconds budget);
    bool hasMatchCallback(int callbackRef) const { return m_matches.contains(callbackRef); }
    bool callMatchCallback(int callbackRef, bool matched, std::chrono::milliseconds budget);
    bool hasStreamCallback(int callbackRef) const { return m_streamCallbacks.contains(callbackRef); }
    bool callStreamCallback(int callbackRef, const std::string& line, std::chrono::milliseconds budget);
    void releaseStreamCallback(int callbackRef) { m_streamCallbacks.release(m_context.thread, callbackRef); }

  private:
    // An active runStream child; `alive` clears on process exit so the slot can be reused.
    struct Stream {
      std::shared_ptr<std::atomic<bool>> cancel;
      std::shared_ptr<std::atomic<bool>> alive;
    };

    ApiModuleContext& m_context;
    CallbackRefs m_commands;
    CallbackRefs m_matches;
    CallbackRefs m_streamCallbacks;
    std::vector<Stream> m_streams;
    CommandResultHandler m_commandResultHandler;
    MatchResultHandler m_matchResultHandler;
    StreamLineHandler m_streamLineHandler;
    StreamExitHandler m_streamExitHandler;
  };

} // namespace scripting
