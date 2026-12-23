#include "scripting/runtime/script_setting_reads.h"

#include <algorithm>

namespace scripting {

  namespace {
    // True when `path` resolves to the same value (or to nothing) in both snapshots.
    bool configValueEqual(const toml::table* previous, const toml::table* current, std::string_view path) {
      const toml::node* before = previous != nullptr ? previous->at_path(path).node() : nullptr;
      const toml::node* after = current != nullptr ? current->at_path(path).node() : nullptr;
      if (before == nullptr || after == nullptr) {
        return before == after;
      }
      return toml::node_view<const toml::node>(before) == toml::node_view<const toml::node>(after);
    }
  } // namespace

  void ScriptSettingReads::add(std::string_view path) {
    std::scoped_lock lock(m_mutex);
    m_paths.emplace(path);
  }

  void ScriptSettingReads::clear() {
    std::scoped_lock lock(m_mutex);
    m_paths.clear();
  }

  bool ScriptSettingReads::changedBetween(const toml::table* previous, const toml::table* current) const {
    std::scoped_lock lock(m_mutex);
    return std::ranges::any_of(m_paths, [&](const std::string& path) {
      return !configValueEqual(previous, current, path);
    });
  }

} // namespace scripting
