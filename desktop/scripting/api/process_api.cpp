#include "scripting/api/process_api.h"

#include "scripting/api/lua_marshal.h"
#include "system/process/line_buffer.h"
#include "system/process/process.h"
#include "system/terminal_launch.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <thread>

namespace scripting {

  namespace {
    constexpr auto kDefaultCommandTimeout = std::chrono::milliseconds(5000);
    constexpr auto kMinCommandTimeout = std::chrono::milliseconds(50);
    constexpr auto kMaxCommandTimeout = std::chrono::milliseconds(60000);
    constexpr std::size_t kMaxAsyncCommandOutputBytes = 1024 * 1024;
    constexpr std::size_t kMaxAsyncCommandsPerHost = 8;
    constexpr std::size_t kMaxAsyncProcessMatchesPerHost = 16;
    constexpr std::size_t kMaxStreamsPerHost = 4;

    // Caps the threads all plugins together keep waiting on processes.
    class ThreadSlots {
    public:
      explicit constexpr ThreadSlots(int limit) : m_limit(limit) {}

      bool acquire() {
        int current = m_used.load(std::memory_order_relaxed);
        while (current < m_limit) {
          if (m_used.compare_exchange_weak(current, current + 1, std::memory_order_relaxed)) {
            return true;
          }
        }
        return false;
      }
      void release() { m_used.fetch_sub(1, std::memory_order_relaxed); }

    private:
      std::atomic<int> m_used{0};
      int m_limit;
    };

    constinit ThreadSlots g_commandSlots(32);
    constinit ThreadSlots g_matchSlots(64);
    constinit ThreadSlots g_detachedSlots(32);

    bool startDetachedProcessAsync(std::vector<std::string> args) {
      if (args.empty() || args.front().empty() || !g_detachedSlots.acquire()) {
        return false;
      }

      try {
        std::thread([args = std::move(args)] mutable {
          try {
            (void)process::launchApplication(args);
          } catch (...) {
          }
          g_detachedSlots.release();
        }).detach();
      } catch (...) {
        g_detachedSlots.release();
        return false;
      }

      return true;
    }

    std::vector<std::string> processArgsFromLua(lua_State* L, int index) {
      luaL_checktype(L, index, LUA_TTABLE);
      const int count = lua_objlen(L, index);
      if (count == 0) {
        luaL_argerror(L, index, "argv must contain an executable");
      }

      std::vector<std::string> args;
      args.reserve(static_cast<std::size_t>(count));
      for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, index, i);
        if (lua_type(L, -1) != LUA_TSTRING) {
          luaL_error(L, "argv[%d] must be a string", i);
        }
        size_t len = 0;
        const char* value = lua_tolstring(L, -1, &len);
        std::string arg(value, len);
        lua_pop(L, 1);
        if (arg.contains('\0')) {
          luaL_error(L, "argv[%d] must not contain NUL bytes", i);
        }
        args.push_back(std::move(arg));
      }
      if (args.front().empty()) {
        luaL_argerror(L, index, "argv executable must not be empty");
      }
      return args;
    }

    std::chrono::milliseconds commandTimeoutFromLua(lua_State* L) {
      const double rawTimeout = luaL_optnumber(
          L, 3,
          static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(kDefaultCommandTimeout).count())
      );
      const double timeoutMs =
          std::isfinite(rawTimeout) ? rawTimeout : static_cast<double>(kDefaultCommandTimeout.count());
      const double bounded = std::clamp(
          timeoutMs, static_cast<double>(kMinCommandTimeout.count()), static_cast<double>(kMaxCommandTimeout.count())
      );
      return std::chrono::milliseconds(static_cast<int>(bounded));
    }

    int luau_runAsync(lua_State* L) {
      std::vector<std::string> args;
      if (lua_type(L, 1) == LUA_TSTRING) {
        size_t len = 0;
        const char* cmd = lua_tolstring(L, 1, &len);
        if (len != 0) {
          args = {"/bin/sh", "-c", std::string(cmd, len)};
        }
      } else if (lua_type(L, 1) == LUA_TTABLE) {
        args = processArgsFromLua(L, 1);
      } else {
        luaL_argerror(L, 1, "expected a shell command string or argv table");
      }

      if (lua_isnoneornil(L, 2)) {
        const bool ok = startDetachedProcessAsync(std::move(args));
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
      }

      luaL_checktype(L, 2, LUA_TFUNCTION);

      auto& api = boundOwner<ProcessApi>(L);

      const auto timeout = commandTimeoutFromLua(L);
      const int callbackRef = lua_ref(L, 2);
      const bool ok = api.startCommand(std::move(args), callbackRef, timeout);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_runStream(lua_State* L) {
      const std::string_view cmd = checkString(L, 1);
      luaL_checktype(L, 2, LUA_TFUNCTION);

      auto& api = boundOwner<ProcessApi>(L);

      const int callbackRef = lua_ref(L, 2);
      bool ok = api.startStream(std::string(cmd), callbackRef);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_runInTerminal(lua_State* L) {
      auto prepared = terminal_launch::prepareCommand(checkString(L, 1));
      const bool ok = prepared.has_value() && startDetachedProcessAsync(std::move(*prepared));
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_commandExists(lua_State* L) {
      const char* name = luaL_checkstring(L, 1);
      lua_pushboolean(L, process::commandExists(name) ? 1 : 0);
      return 1;
    }

    int luau_flatpakAppInstalled(lua_State* L) {
      const std::string_view appId = checkString(L, 1);
      lua_pushboolean(L, process::flatpakAppInstalled(appId) ? 1 : 0);
      return 1;
    }

    int luau_portalAvailable(lua_State* L) {
      lua_pushboolean(L, process::desktopPortalAvailable() ? 1 : 0);
      return 1;
    }

    int luau_processMatches(lua_State* L) {
      const int count = lua_gettop(L);
      luaL_checktype(L, 1, LUA_TFUNCTION);

      auto& api = boundOwner<ProcessApi>(L);

      std::vector<std::string> needles;
      needles.reserve(static_cast<std::size_t>(std::max(0, count - 1)));
      for (int i = 2; i <= count; ++i) {
        const std::string_view needle = checkString(L, i);
        needles.emplace_back(needle);
      }

      const int callbackRef = lua_ref(L, 1);
      bool ok = api.startMatch(std::move(needles), callbackRef);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"runAsync", luau_runAsync},
        {"runStream", luau_runStream},
        {"runInTerminal", luau_runInTerminal},
        {"commandExists", luau_commandExists},
        {"processMatches", luau_processMatches},
        {"flatpakAppInstalled", luau_flatpakAppInstalled},
        {"portalAvailable", luau_portalAvailable},
    };
  } // namespace

  ProcessApi::~ProcessApi() {
    for (const auto& stream : m_streams) {
      stream.cancel->store(true, std::memory_order_relaxed);
    }
  }

  void ProcessApi::bindTo(lua_State* L) { bind(L, kFunctions, *this); }

  bool ProcessApi::startCommand(std::vector<std::string> args, int callbackRef, std::chrono::milliseconds timeout) {
    if (args.empty()
        || args.front().empty()
        || m_commands.size() >= kMaxAsyncCommandsPerHost
        || !m_commandResultHandler
        || !g_commandSlots.acquire()) {
      return false;
    }

    try {
      std::thread([hostId = m_context.hostId, callbackRef, args = std::move(args), timeout,
                   handler = m_commandResultHandler] mutable {
        auto result = process::runSyncWithTimeoutAndOutputLimit(args, timeout, kMaxAsyncCommandOutputBytes);
        g_commandSlots.release();
        handler(hostId, callbackRef, std::move(result));
      }).detach();
    } catch (...) {
      g_commandSlots.release();
      return false;
    }

    m_commands.add(callbackRef);
    return true;
  }

  bool ProcessApi::startMatch(std::vector<std::string> needles, int callbackRef) {
    if (needles.empty()
        || m_matches.size() >= kMaxAsyncProcessMatchesPerHost
        || std::ranges::any_of(needles, [](const auto& needle) { return needle.empty(); })
        || !m_matchResultHandler
        || !g_matchSlots.acquire()) {
      return false;
    }

    try {
      std::thread([hostId = m_context.hostId, callbackRef, needles = std::move(needles),
                   handler = m_matchResultHandler] mutable {
        bool matched = false;
        try {
          matched = process::commandLineMatchesAll(needles);
        } catch (...) {
        }
        g_matchSlots.release();
        handler(hostId, callbackRef, matched);
      }).detach();
    } catch (...) {
      g_matchSlots.release();
      return false;
    }

    m_matches.add(callbackRef);
    return true;
  }

  bool ProcessApi::startStream(std::string command, int callbackRef) {
    // Drop finished streams so the per-host cap only counts live children.
    std::erase_if(m_streams, [](const Stream& stream) { return !stream.alive->load(std::memory_order_relaxed); });

    if (command.empty() || m_streams.size() >= kMaxStreamsPerHost || !m_streamLineHandler || !m_streamExitHandler) {
      return false;
    }

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto alive = std::make_shared<std::atomic<bool>>(true);

    process::RunCallbacks callbacks;
    // Runs on the process worker thread: split chunks into lines and marshal each
    // back to the runtime thread (the handler enqueues into the runtime mailbox).
    callbacks.stdOut = [hostId = m_context.hostId, callbackRef, handler = m_streamLineHandler,
                        buffer = std::make_shared<process::LineBuffer>()](std::string_view chunk) {
      buffer->append(chunk, [&](std::string line) { handler(hostId, callbackRef, std::move(line)); });
    };
    callbacks.onExit = [hostId = m_context.hostId, callbackRef, handler = m_streamExitHandler,
                        alive](const process::RunResult&) {
      alive->store(false, std::memory_order_relaxed);
      handler(hostId, callbackRef);
    };

    process::RunOptions options;
    options.cancel = cancel;
    options.maxOutputBytes = 0; // stream only; do not accumulate for onExit
    if (!process::runAsync({"/bin/sh", "-c", std::move(command)}, std::move(callbacks), std::move(options))) {
      return false;
    }
    m_streams.push_back({.cancel = std::move(cancel), .alive = std::move(alive)});
    m_streamCallbacks.add(callbackRef);
    return true;
  }

  bool
  ProcessApi::callCommandCallback(int callbackRef, const process::RunResult& result, std::chrono::milliseconds budget) {
    lua_State* L = m_context.thread;
    m_commands.take(L, callbackRef);
    lua_createtable(L, 0, 6);
    setTableInteger(L, "exitCode", result.exitCode);
    setTableString(L, "stdout", result.out);
    setTableString(L, "stderr", result.err);
    setTableBool(L, "timedOut", result.timedOut);
    setTableBool(L, "stdoutTruncated", result.outTruncated);
    setTableBool(L, "stderrTruncated", result.errTruncated);
    return m_context.calls.call(L, "async command callback", 1, budget);
  }

  bool ProcessApi::callMatchCallback(int callbackRef, bool matched, std::chrono::milliseconds budget) {
    lua_State* L = m_context.thread;
    m_matches.take(L, callbackRef);
    lua_pushboolean(L, matched ? 1 : 0);
    return m_context.calls.call(L, "process match callback", 1, budget);
  }

  bool ProcessApi::callStreamCallback(int callbackRef, const std::string& line, std::chrono::milliseconds budget) {
    // Fires repeatedly; the ref is released when the process ends.
    lua_State* L = m_context.thread;
    lua_getref(L, callbackRef);
    pushString(L, line);
    return m_context.calls.call(L, "stream callback", 1, budget);
  }

} // namespace scripting
