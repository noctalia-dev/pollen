#include "features/keybinds/shortcut_groups.h"

#include "model/model.h"
#include "util/string_utils.h"

#include <algorithm>
#include <glib.h>

namespace pollen {
  namespace {
    // Digit runs sort numerically, so workspace 10 follows workspace 9.
    std::string sortKey(const std::string& label) {
      g_autofree char* folded = g_utf8_casefold(label.c_str(), -1);
      g_autofree char* key = g_utf8_collate_key_for_filename(folded, -1);
      return key;
    }
  } // namespace

  std::vector<ShortcutGroup> shortcutGroups(const Model& model, std::string_view query) {
    std::vector<ShortcutGroup> groups;
    const auto& bindings = model.keybinds.items();
    std::vector<std::string> keys(bindings.size());
    // A filtered-out shortcut can still conflict with a visible one.
    const auto overlaps = model.keybinds.overlaps(std::get<std::string>(model.get("general.mod_key")));
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      const auto& binding = bindings[i];
      if (!query.empty() && !keybindMatches(binding, query)) {
        continue;
      }
      const auto id = keybindGroup(binding);
      auto group = std::ranges::find(groups, id, &ShortcutGroup::id);
      if (group == groups.end()) {
        groups.push_back({id, optionLabel(id), {}, {}});
        group = std::prev(groups.end());
      }
      keys[i] = sortKey(keybindActionLabel(binding));
      group->indices.push_back(i);
      if (auto match = overlaps.find(i); match != overlaps.end()) {
        group->overlaps.insert(*match);
      }
    }
    for (auto& group : groups) {
      std::ranges::stable_sort(group.indices, {}, [&](std::size_t i) -> const auto& { return keys[i]; });
    }
    std::ranges::sort(groups, {}, [](const ShortcutGroup& group) { return sortKey(group.title); });
    return groups;
  }

  std::vector<const Setting*> desktopShortcuts(const Model& model, std::string_view query) {
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
    std::vector<const Setting*> matches;
    for (const auto& field : settings()) {
      if (field.page != "keybinds" || field.storage != Storage::Desktop) {
        continue;
      }
      if (!terms.empty()) {
        auto keywords = field.title();
        if (model.supported(field)) {
          for (const auto& chord : std::get<StringList>(model.get(field))) {
            keywords += ' ';
            keywords += chord;
          }
        }
        const auto text = StringUtils::normalizeForSearch(keywords);
        const auto description = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(field.description()));
        if (!std::ranges::all_of(terms, [&](const auto& term) {
              return text.contains(term)
                  || std::ranges::any_of(description, [&](const auto& word) { return word.starts_with(term); });
            })) {
          continue;
        }
      }
      matches.push_back(&field);
    }
    std::ranges::stable_sort(matches, {}, [](const Setting* field) { return sortKey(field->title()); });
    return matches;
  }
} // namespace pollen
