#pragma once

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

struct lua_State;

namespace scripting {

  // Runs plugin callbacks under a CPU budget and logs the ones that fail. One per VM, used from the thread that
  // drains it.
  class ScriptCaller {
  public:
    // `runtimeName` identifies the plugin entry in every logged failure.
    explicit ScriptCaller(std::string runtimeName) : m_runtimeName(std::move(runtimeName)) {}

    // Calls the function below its `args` arguments on top of the stack and pops all of them. `name` identifies the
    // call in logs.
    bool call(lua_State* L, std::string_view name, int args, std::chrono::milliseconds budget);
    // Raises a Luau error once the running call is over its budget. Runs between VM instructions.
    void interruptIfExceeded(lua_State* L);

    bool lastCallTimedOut() const noexcept { return m_timedOut; }
    // Message of the most recent failed call or load, cleared when a call succeeds.
    const std::string& lastError() const noexcept { return m_lastError; }
    void setLastError(std::string error) { m_lastError = std::move(error); }

    // Names the binding the CPU deadline was crossed inside, for the overrun message only.
    // Arms only when the deadline is still ahead on entry, so a binding that merely runs
    // after an already-blown budget is not blamed. Wrap bindings that can block. Never extends
    // the deadline and never feeds health policy; an overrun with no recorded crossing means
    // the Luau code itself ran long.
    class CrossingScope {
    public:
      CrossingScope(ScriptCaller& caller, std::string_view binding, std::string_view detail)
          : m_caller(caller), m_binding(binding), m_detail(detail), m_armed(!caller.deadlineCrossed()) {}
      ~CrossingScope() {
        if (m_armed && m_caller.deadlineCrossed()) {
          m_caller.recordCrossing(m_binding, m_detail);
        }
      }

      CrossingScope(const CrossingScope&) = delete;
      CrossingScope& operator=(const CrossingScope&) = delete;

    private:
      ScriptCaller& m_caller;
      std::string_view m_binding;
      std::string_view m_detail;
      bool m_armed;
    };

  private:
    bool deadlineCrossed() const noexcept;
    void recordCrossing(std::string_view binding, std::string_view detail);
    // Collapse identical repeated call failures into one line plus a suppressed count.
    void logFailure(std::string_view name, std::string_view error);

    std::string m_runtimeName;
    std::chrono::nanoseconds m_cpuDeadline{};
    std::string m_callName;
    // Binding the CPU deadline was crossed inside, if any; cleared when a call starts.
    std::string m_crossedIn;
    std::string m_lastError;
    // Dedupe key for repeated failures: same callback and same message inside the window.
    std::string m_lastLoggedCall;
    std::string m_lastLoggedError;
    std::chrono::steady_clock::time_point m_lastLoggedErrorAt;
    std::size_t m_suppressedFailures = 0;
    bool m_active = false;
    bool m_timedOut = false;
  };

} // namespace scripting
