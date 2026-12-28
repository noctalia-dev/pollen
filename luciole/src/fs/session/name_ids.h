#pragma once

#include "fs/directory_entries.h"
#include "fs/name_hash.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace luciole {
  // Session IDs by child name. Published entries already carry both, so the table indexes them (4 bytes a slot)
  // and only keeps the names monitor events changed since that publication.
  class NameIds {
  public:
    void clear() {
      m_entries = {};
      m_slots.clear();
      m_changes.clear();
    }

    // The first entry of a name wins, like the scan that assigned the IDs.
    void index(const DirectoryEntries& entries) {
      m_entries = entries;
      m_changes.clear();
      m_slots.assign(entries.empty() ? 0 : std::bit_ceil(entries.size() * 2), kEmpty);
      for (std::uint32_t i = 0; i < entries.size(); ++i) {
        const auto slot = probe(entries.brief(i).name);
        if (m_slots[slot] == kEmpty) {
          m_slots[slot] = i;
        }
      }
    }

    std::optional<std::size_t> findIndex(std::string_view name) const {
      if (m_slots.empty()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      return slot == kEmpty ? std::nullopt : std::optional<std::size_t>(slot);
    }

    std::optional<std::uint64_t> find(std::string_view name) const {
      if (const auto changed = m_changes.find(name); changed != m_changes.end()) {
        return changed->second;
      }
      if (m_slots.empty()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      return slot == kEmpty ? std::nullopt : std::optional(m_entries.brief(slot).id);
    }

    bool changed(std::string_view name) const { return m_changes.contains(name); }

    // For unmonitored refreshes: preserves an entry's ID when name, kind and (if reported) file identity match.
    std::optional<std::uint64_t> findMatching(const DirectoryEntry& entry) const {
      if (m_slots.empty() || m_changes.contains(entry.name)) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(entry.name)];
      if (slot == kEmpty) {
        return std::nullopt;
      }
      const auto* previous = m_entries.known(slot);
      if (!previous || previous->type != entry.type || previous->symlink != entry.symlink) {
        return std::nullopt;
      }
      const auto oldId = previous->identity();
      const auto newId = entry.identity();
      if (oldId && newId) {
        return *oldId == *newId ? std::optional(previous->id) : std::nullopt;
      }
      return !oldId && !newId ? std::optional(previous->id) : std::nullopt;
    }

    std::optional<std::uint64_t>
    findMatchingCatalogue(std::string_view name, std::uint64_t inodeHint, FileType type, bool symlink) const {
      if (m_slots.empty() || m_changes.contains(name) || !m_entries.isCatalogue()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      if (slot == kEmpty) {
        return std::nullopt;
      }
      const auto& previous = m_entries.catalogue()->items[slot];
      const bool sameInode = (previous.inodeHint == 0 && inodeHint == 0)
          || (previous.inodeHint != 0 && inodeHint != 0 && previous.inodeHint == inodeHint);
      return sameInode && previous.type == type && previous.symlink == symlink ? std::optional(previous.id)
                                                                               : std::nullopt;
    }

    // The indexed entries were replaced by copies in the same order with the same names and IDs.
    void rebase(const DirectoryEntries& entries) {
      if (!m_slots.empty()) {
        m_entries = entries;
      }
    }

    // nullopt forgets the name.
    void set(std::string_view name, std::optional<std::uint64_t> id) {
      if (const auto changed = m_changes.find(name); changed != m_changes.end()) {
        changed->second = id;
      } else {
        m_changes.emplace(std::string(name), id);
      }
    }

    // Every name with an ID.
    void forEach(const std::function<void(std::string_view, std::uint64_t)>& visit) const {
      for (const auto slot : m_slots) {
        if (slot != kEmpty && !m_changes.contains(std::string_view(m_entries.brief(slot).name))) {
          visit(m_entries.brief(slot).name, m_entries.brief(slot).id);
        }
      }
      for (const auto& [name, id] : m_changes) {
        if (id) {
          visit(name, *id);
        }
      }
    }

  private:
    static constexpr std::uint32_t kEmpty = UINT32_MAX;

    // The slot holding `name`, or the empty slot where it would go.
    std::size_t probe(std::string_view name) const {
      const auto mask = m_slots.size() - 1;
      for (auto slot = NameHash{}(name)&mask;; slot = (slot + 1) & mask) {
        if (m_slots[slot] == kEmpty || m_entries.brief(m_slots[slot]).name == name) {
          return slot;
        }
      }
    }

    DirectoryEntries m_entries;
    std::vector<std::uint32_t> m_slots;
    std::unordered_map<std::string, std::optional<std::uint64_t>, NameHash, std::equal_to<>> m_changes;
  };
} // namespace luciole
