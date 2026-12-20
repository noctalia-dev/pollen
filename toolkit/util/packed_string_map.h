#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A read-mostly map from strings to small values: every key in one buffer and a sorted array of fixed-size entries.
// For thousands of short keys it takes a fraction of std::unordered_map<std::string, Value>, which allocates a node
// and often a string per entry. Build it with add() and finish(), then look keys up with find().
template <class Value> class PackedStringMap {
public:
  void add(std::string_view key, Value value) {
    m_entries.push_back(
        {.keyOffset = static_cast<std::uint32_t>(m_keys.size()),
         .keyLength = static_cast<std::uint32_t>(key.size()),
         .value = std::move(value)}
    );
    m_keys.append(key);
  }

  // Sorts the entries for find(). Of equal keys, the last one added wins.
  void finish() {
    std::ranges::stable_sort(m_entries, {}, [this](const Entry& entry) { return keyOf(entry); });
    auto out = m_entries.begin();
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
      const auto next = std::next(it);
      if (next == m_entries.end() || keyOf(*next) != keyOf(*it)) {
        *out++ = std::move(*it);
      }
    }
    m_entries.erase(out, m_entries.end());
    m_keys.shrink_to_fit();
    m_entries.shrink_to_fit();
  }

  [[nodiscard]] const Value* find(std::string_view key) const {
    const auto it = std::ranges::lower_bound(m_entries, key, {}, [this](const Entry& entry) { return keyOf(entry); });
    return it != m_entries.end() && keyOf(*it) == key ? &it->value : nullptr;
  }

  [[nodiscard]] std::size_t size() const noexcept { return m_entries.size(); }

  void clear() {
    m_keys.clear();
    m_entries.clear();
  }

private:
  struct Entry {
    std::uint32_t keyOffset = 0;
    std::uint32_t keyLength = 0;
    Value value{};
  };

  [[nodiscard]] std::string_view keyOf(const Entry& entry) const {
    return {m_keys.data() + entry.keyOffset, entry.keyLength};
  }

  std::string m_keys;
  std::vector<Entry> m_entries;
};
