#include "scripting/script_caller.h"

#include "core/log.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <ctime>

namespace scripting {

  namespace {
    constexpr Logger kLog("luau");
    // Identical call failures inside this window collapse into one logged line.
    constexpr auto kCallFailureLogWindow = std::chrono::seconds(60);

    // CPU time consumed by the calling thread. Callback budgets meter against this, so
    // a worker thread descheduled by a system-wide stall stays within budget. The
    // interrupt hook runs only between VM instructions, so a callback blocked in a
    // syscall is not interruptible at all.
    std::chrono::nanoseconds threadCpuTime() {
      timespec ts{};
      if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
        return std::chrono::nanoseconds::zero();
      }
      return std::chrono::seconds(ts.tv_sec) + std::chrono::nanoseconds(ts.tv_nsec);
    }
  } // namespace

  bool ScriptCaller::call(lua_State* L, std::string_view name, int args, std::chrono::milliseconds budget) {
    m_callName = name;
    m_cpuDeadline = threadCpuTime() + std::max(budget, std::chrono::milliseconds(1));
    m_timedOut = false;
    m_crossedIn.clear();
    m_active = true;
    const int rc = lua_pcall(L, args, 0, 0);
    m_active = false;
    if (rc != 0) {
      const char* err = lua_tostring(L, -1);
      m_lastError = err != nullptr ? err : "";
      logFailure(name, m_lastError);
      lua_pop(L, 1);
      return false;
    }
    m_lastError.clear();
    return true;
  }

  void ScriptCaller::interruptIfExceeded(lua_State* L) {
    if (!m_active) {
      return;
    }
    if (threadCpuTime() <= m_cpuDeadline) {
      return;
    }
    m_timedOut = true;
    m_active = false;
    // No recorded crossing means no instrumented binding was running when the deadline
    // passed, i.e. the Luau code itself ran long. Say nothing rather than guess.
    // m_crossedIn already carries its own formatting: luaL_error unwinds this frame,
    // so nothing local may own memory here.
    luaL_error(L, "script callback '%s' exceeded its CPU budget%s", m_callName.c_str(), m_crossedIn.c_str());
  }

  bool ScriptCaller::deadlineCrossed() const noexcept { return m_active && threadCpuTime() > m_cpuDeadline; }

  void ScriptCaller::recordCrossing(std::string_view binding, std::string_view detail) {
    if (!m_crossedIn.empty()) {
      return; // first crossing wins; later bindings ran with the budget already blown
    }
    m_crossedIn = " (crossed during ";
    m_crossedIn += binding;
    if (!detail.empty()) {
      m_crossedIn += " \"";
      m_crossedIn += detail;
      m_crossedIn += '"';
    }
    m_crossedIn += ')';
  }

  void ScriptCaller::logFailure(std::string_view name, std::string_view error) {
    // A misbehaving script fails on every tick. Log the first occurrence of a failure,
    // then collapse repeats into a count. The key is (callback, message): the same text
    // raised from update() and from onClick() are different facts and both get logged.
    const auto now = std::chrono::steady_clock::now();
    if (name == m_lastLoggedCall && error == m_lastLoggedError && now - m_lastLoggedErrorAt < kCallFailureLogWindow) {
      ++m_suppressedFailures;
      return;
    }
    if (m_suppressedFailures > 0) {
      kLog.error(
          "plugin {}: {} more identical failures from '{}' suppressed", m_runtimeName, m_suppressedFailures,
          m_lastLoggedCall
      );
      m_suppressedFailures = 0;
    }
    m_lastLoggedCall = name;
    m_lastLoggedError = error;
    m_lastLoggedErrorAt = now;
    kLog.error("plugin {}: call to '{}' failed: {}", m_runtimeName, name, error.empty() ? "(no error)" : error);
  }

} // namespace scripting
