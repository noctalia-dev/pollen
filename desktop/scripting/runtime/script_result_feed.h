#pragma once

#include "scripting/script_runtime_types.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace scripting {

  // Who receives a script's results, and the state a late subscriber is caught up with. Not synchronized:
  // ScriptRuntime guards it with its mutex and calls the subscribers itself, outside of it.
  class ScriptResultFeed {
  public:
    using SubscriberId = std::uint64_t;

    SubscriberId add(ScriptResultCallback callback);
    void remove(SubscriberId id) { m_subscribers.erase(id); }
    void removeAll() { m_subscribers.clear(); }
    // Empty when the subscriber is gone.
    ScriptResultCallback find(SubscriberId id) const;

    // Everything the current load published so far, or null before it published anything.
    const ScriptResult* replay() const;
    // A reload starts over.
    void resetReplay() { m_replay = {}; }
    // Folds the result into the replay and returns the subscribers to hand it to.
    std::vector<ScriptResultCallback> publish(const ScriptResult& result);

  private:
    std::unordered_map<SubscriberId, ScriptResultCallback> m_subscribers;
    SubscriberId m_nextId = 1;
    ScriptResult m_replay;
  };

} // namespace scripting
