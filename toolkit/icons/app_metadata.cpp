#include "icons/app_identity.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>

namespace app_identity {
  namespace {
    std::string lowerIdentifier(std::string_view value) { return StringUtils::toLower(desktopId(value)); }

    bool isDesktopTokenDelimiter(char c) {
      return c == '-' || c == '_' || c == '.' || std::isspace(static_cast<unsigned char>(c)) != 0;
    }

    // A stream for a sequel must not inherit the base game's artwork.
    bool isSequel(std::string_view term, std::string_view name) {
      if (name.empty()
          || !term.starts_with(name)
          || term.size() == name.size()
          || !isDesktopTokenDelimiter(term[name.size()])) {
        return false;
      }
      term.remove_prefix(name.size());
      while (!term.empty() && isDesktopTokenDelimiter(term.front())) {
        term.remove_prefix(1);
      }
      while (!term.empty() && isDesktopTokenDelimiter(term.back())) {
        term.remove_suffix(1);
      }
      static constexpr std::string_view numbers[] = {
          "ii",  "iii",   "iv",   "v",    "vi",  "vii",   "viii",  "ix",   "x",   "xi",     "xii",
          "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve",
      };
      return !term.empty() && (std::ranges::contains(numbers, term) || std::ranges::all_of(term, [](unsigned char ch) {
                                 return std::isdigit(ch) != 0;
                               }));
    }

    // Only whole tokens can match. For example, "dark hours" must not select Ark.
    bool matchesField(std::string_view term, std::string_view field) {
      if (term == field) {
        return true;
      }
      if (term.size() < 2 || field.size() < 2 || isSequel(term, field)) {
        return false;
      }
      if (term.size() > field.size()) {
        std::swap(term, field);
      }
      for (auto pos = field.find(term); pos != std::string_view::npos; pos = field.find(term, pos + 1)) {
        const auto end = pos + term.size();
        if ((pos == 0 || isDesktopTokenDelimiter(field[pos - 1]))
            && (end == field.size() || isDesktopTokenDelimiter(field[end]))) {
          return true;
        }
      }
      return false;
    }

    bool isValidDesktopMatch(std::string_view key, const DesktopEntry& entry) {
      return matchesField(key, lowerIdentifier(entry.id))
          || matchesField(key, lowerIdentifier(entry.name))
          || matchesField(key, lowerIdentifier(entry.icon));
    }

    // An unrelated launcher that happens to sort first must never win a tie.
    template <typename Matches>
    const DesktopEntry* uniqueMatch(std::span<const DesktopEntry> entries, Matches matches) {
      const DesktopEntry* match = nullptr;
      for (const auto& entry : entries) {
        if (matches(entry)) {
          if (match && match->id != entry.id) {
            return nullptr;
          }
          match = &entry;
        }
      }
      return match;
    }
  } // namespace

  std::optional<DesktopEntry>
  findByMetadata(std::span<const std::string_view> hints, std::span<const DesktopEntry> entries) {
    std::vector<std::string> terms;
    for (auto hint : hints) {
      auto key = lowerIdentifier(StringUtils::trim(hint));
      if (key.empty() || std::ranges::contains(terms, key)) {
        continue;
      }
      if (auto match = findDesktopEntryExact(key, entries)) {
        return match;
      }
      terms.push_back(std::move(key));
    }

    for (const auto& key : terms) {
      if (const auto* match = uniqueMatch(entries, [&](const DesktopEntry& entry) {
            return !entry.exec.empty() && lowerIdentifier(entry.program()) == key;
          })) {
        return *match;
      }
      if (auto match = findDesktopEntry(key, entries)) {
        if (!isSequel(key, lowerIdentifier(match->name)) && !isSequel(key, lowerIdentifier(match->id))) {
          return match;
        }
      }
    }
    for (const auto& key : terms) {
      if (const auto* match =
              uniqueMatch(entries, [&](const DesktopEntry& entry) { return isValidDesktopMatch(key, entry); })) {
        return *match;
      }
    }
    return std::nullopt;
  }

  std::vector<std::string> programIconNames(const ProgramIconHints& hints) {
    std::vector<std::string> names;
    const auto append = [&](std::string_view value) {
      if (value.empty()) {
        return;
      }
      auto name = lowerIdentifier(value.substr(0, value.find(" - ")));
      std::ranges::replace_if(name, [](char c) { return c == ' ' || c == '_'; }, '-');
      if (!name.empty() && !std::ranges::contains(names, name)) {
        names.push_back(name);
        names.push_back(name + ".desktop");
      }
    };
    append(hints.name);
    append(hints.binary);
    append(hints.appId);
    if (hints.gameRuntime) {
      names.insert(
          names.end(), {"wine", "steam", "applications-games", "application-x-executable", "application-default-icon"}
      );
    }
    // Electron streams often report the browser's icon instead of the application's.
    append(hints.icon);
    return names;
  }
} // namespace app_identity
