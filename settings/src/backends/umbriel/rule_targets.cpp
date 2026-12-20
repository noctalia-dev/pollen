#include "backends/umbriel/rule_targets.h"

#include "backends/config_document.h"
#include "model/model.h"
#include "umbriel-ipc/client.h"

#include <set>

namespace pollen::umbriel {
  StringList ruleTargets(std::string_view socket, std::string_view page) {
    // Suggestions are optional. Manual matching stays available if the listing fails.
    if (socket.empty()) {
      return {};
    }
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    const bool layers = collectionKind(page) == CollectionKind::LayerRules;
    const auto entries = layers ? ipc::layers(socket, until) : ipc::windows(socket, until);
    if (!entries) {
      return {};
    }
    std::set<std::string> names;
    for (const auto& entry : *entries) {
      const auto& id = lookup(entry, layers ? "namespace" : "app_id");
      if (id.is_string() && !id.get_ref<const std::string&>().empty()) {
        names.insert(id.get<std::string>());
      }
    }
    return {names.begin(), names.end()};
  }
} // namespace pollen::umbriel
