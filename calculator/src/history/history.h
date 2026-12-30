#pragma once

#include "engine.h"

#include <deque>
#include <filesystem>
#include <optional>

namespace calc {
  struct Entry {
    std::string expression;
    Answer answer;
    std::optional<Angle> angle;
    std::optional<programmer::Format> format;
  };

  class History {
  public:
    explicit History(const std::filesystem::path& directory);
    const std::deque<Entry>& entries() const { return m_entries; }
    bool remember() const { return m_remember; }
    bool failed() const { return m_failed; }

    void add(Entry entry);
    void clear();
    void setRemember(bool enabled);

  private:
    void load();
    bool save() const;

    std::filesystem::path m_file;
    std::deque<Entry> m_entries;
    bool m_remember = false;
    bool m_failed = false;
  };
} // namespace calc
