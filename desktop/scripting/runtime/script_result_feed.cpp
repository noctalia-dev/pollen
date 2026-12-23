#include "scripting/runtime/script_result_feed.h"

#include "scripting/runtime/script_result_merge.h"

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

namespace scripting {

  ScriptResultFeed::SubscriberId ScriptResultFeed::add(ScriptResultCallback callback) {
    const SubscriberId id = m_nextId++;
    m_subscribers.emplace(id, std::move(callback));
    return id;
  }

  ScriptResultCallback ScriptResultFeed::find(SubscriberId id) const {
    const auto it = m_subscribers.find(id);
    return it != m_subscribers.end() ? it->second : ScriptResultCallback{};
  }

  const ScriptResult* ScriptResultFeed::replay() const {
    const bool ready = !m_replay.patch.empty() || m_replay.hasOnIpcKnown || m_replay.modulePathsKnown;
    return ready ? &m_replay : nullptr;
  }

  std::vector<ScriptResultCallback> ScriptResultFeed::publish(const ScriptResult& result) {
    m_replay.generation = result.generation;
    mergePatch(m_replay.patch, result.patch);
    if (result.hasOnIpcKnown) {
      m_replay.hasOnIpcKnown = true;
      m_replay.hasOnIpc = result.hasOnIpc;
    }
    if (result.modulePathsKnown) {
      m_replay.modulePathsKnown = true;
      m_replay.modulePaths = result.modulePaths;
    }
    m_replay.unhealthy = result.unhealthy;
    m_replay.ok = m_replay.ok && result.ok;
    m_replay.timedOut = m_replay.timedOut || result.timedOut;
    m_replay.error = result.error;
    m_replay.callbackName = result.callbackName;

    std::vector<ScriptResultCallback> callbacks;
    callbacks.reserve(m_subscribers.size());
    std::ranges::copy(m_subscribers | std::views::values, std::back_inserter(callbacks));
    return callbacks;
  }

} // namespace scripting
