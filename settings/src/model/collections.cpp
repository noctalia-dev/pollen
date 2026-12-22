#include "i18n/i18n.h"
#include "model/model.h"
#include "util/string_utils.h"

#include <algorithm>
#include <regex>

namespace pollen {
  const Collections& defaultCollections() {
    static const Collections defaults{
        {"rules",
         {.itemKey = "settings.collections.rule",
          .path = "window_rule",
          .labelKey = "window_rule[].match.app_id",
          .kind = CollectionKind::WindowRules}},
        {"layers",
         {.itemKey = "settings.collections.layer",
          .path = "layer_rule",
          .labelKey = "layer_rule[].match.namespace",
          .kind = CollectionKind::LayerRules}},
        {"workspace-rules",
         {.itemKey = "settings.collections.workspace",
          .addKey = "settings.collections.add-workspace",
          .path = "workspace",
          .labelKey = "workspace[].name"}},
        {"scratchpads",
         {.itemKey = "settings.collections.scratchpad",
          .addKey = "settings.scratchpads.add",
          .path = "scratchpad",
          .labelKey = "scratchpad[].name",
          .kind = CollectionKind::Scratchpads}},
        {"input-devices",
         {.itemKey = "settings.collections.device",
          .addKey = "settings.collections.add-device",
          .path = "input.device",
          .labelKey = "input.device[].name"}},
    };
    return defaults;
  }

  CollectionKind collectionKind(std::string_view page) {
    const auto& all = defaultCollections();
    const auto it = all.find(std::string(page));
    return it == all.end() ? CollectionKind::Generic : it->second.kind;
  }

  namespace {
    constexpr std::string_view metacharacters = R"(\^$.|?*+()[]{})";
  }

  std::string RulePattern::expression() const {
    if (mode == Mode::Regex) {
      return text;
    }
    std::string result;
    if (mode == Mode::Is || mode == Mode::StartsWith) {
      result += '^';
    }
    for (char c : text) {
      if (metacharacters.contains(c)) {
        result += '\\';
      }
      result += c;
    }
    if (mode == Mode::Is || mode == Mode::EndsWith) {
      result += '$';
    }
    return result;
  }

  RulePattern RulePattern::parse(const std::string& expression) {
    std::string_view literal = expression;
    const bool start = literal.starts_with('^');
    if (start) {
      literal.remove_prefix(1);
    }
    RulePattern result;
    bool end = false;
    while (!literal.empty()) {
      if (literal == "$") {
        end = true;
        break;
      }
      if (literal.starts_with('\\') && literal.size() > 1 && metacharacters.contains(literal[1])) {
        literal.remove_prefix(1);
      } else if (metacharacters.contains(literal.front())) {
        return {Mode::Regex, expression};
      }
      result.text += literal.front();
      literal.remove_prefix(1);
    }
    if (result.text.empty()) {
      return {Mode::Regex, expression};
    }
    result.mode = start ? (end ? Mode::Is : Mode::StartsWith) : (end ? Mode::EndsWith : Mode::Contains);
    return result;
  }

  bool RulePattern::valid() const {
    if (text.empty()) {
      return false;
    }
    if (mode == Mode::Regex) {
      try {
        static_cast<void>(std::regex(text));
      } catch (const std::regex_error&) {
        return false;
      }
    }
    return true;
  }

  void Model::editRule(const std::string& page, std::optional<std::size_t> index) {
    const auto& entries = collections.at(page).entries;
    ruleDraft = RuleDraft{page, index, index ? entries.at(*index) : Record{}};
  }

  bool Model::applyRule() {
    if (!ruleDraft || std::ranges::none_of(ruleDraft->entry.fields, [](const auto& pair) {
          return !pair.first.contains("[].match.");
        })) {
      return false;
    }
    auto& rules = collections.at(ruleDraft->page);
    if (ruleDraft->index) {
      rules.selected = *ruleDraft->index;
    } else {
      rules.add();
    }
    rules.entries.at(rules.selected) = std::move(ruleDraft->entry);
    ruleDraft.reset();
    return true;
  }

  std::string Collection::label(std::size_t index) const {
    const auto& fields = entries.at(index).fields;
    auto value = fields.find(labelKey);
    if (value == fields.end() && kind == CollectionKind::WindowRules) {
      value = fields.find("window_rule[].match.title");
    }
    if (value != fields.end()) {
      if (const auto* items = std::get_if<StringList>(&value->second)) {
        return StringUtils::join(*items, ", ");
      }
      return std::get<std::string>(value->second);
    }
    if (kind == CollectionKind::WindowRules) {
      return i18n::tr("settings.collections.all-windows");
    }
    return i18n::tr(itemKey) + " " + std::to_string(index + 1);
  }

  StringList Collection::names(bool useInherited) const {
    StringList result;
    for (const auto& entry : useInherited ? inherited : entries) {
      if (auto it = entry.fields.find(labelKey); it != entry.fields.end()) {
        if (const auto* items = std::get_if<StringList>(&it->second)) {
          result.insert(result.end(), items->begin(), items->end());
        } else {
          result.push_back(std::get<std::string>(it->second));
        }
      }
    }
    return result;
  }

  void Collection::add() {
    selected = entries.size();
    entries.emplace_back();
  }

  bool Collection::remove() {
    if (entries.empty()) {
      return false;
    }
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(selected));
    if (selected && selected == entries.size()) {
      --selected;
    }
    return true;
  }

  bool Collection::canMove(std::size_t index, int offset) const {
    const auto next = static_cast<std::ptrdiff_t>(index) + offset;
    if (next < 0 || static_cast<std::size_t>(next) >= entries.size()) {
      return false;
    }
    return index < entries.size();
  }

  bool Collection::move(int offset) {
    if (!canMove(selected, offset)) {
      return false;
    }
    const auto target = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(selected) + offset);
    std::swap(entries[selected], entries[target]);
    selected = target;
    return true;
  }
} // namespace pollen
