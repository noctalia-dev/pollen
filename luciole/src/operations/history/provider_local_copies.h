#pragma once

#include "operations/history/provider_copy_proof.h"

#include <optional>

namespace luciole {
  // The published item, and the one it replaced, copied into history's private local folder. Used when a server's
  // permissions cannot keep them private. Each copy has a container of its own, `item` or `previous`.
  class ProviderLocalCopies {
  public:
    ProviderLocalCopies(Location folder, std::string name) : m_folder(std::move(folder)), m_name(std::move(name)) {}
    Location payload(bool predecessor) const;
    // The containers created so far.
    std::vector<std::string> containers() const;
    void store(const Location& source, const provider_history::Tree& proof, bool predecessor, const CancelToken& token);
    void validate(bool replacing, const CancelToken& token) const;
    bool matches(bool predecessor, const provider_history::Tree& tree) const;
    // Copies a payload into `parent` and returns the name it got there.
    Location copyTo(bool predecessor, const Location& parent, const CancelToken& token) const;
    void remove(const CancelToken& token) const;

  private:
    struct Copy {
      bool created = false;
      std::optional<provider_history::DirectoryProof> container;
      std::optional<provider_history::Tree> tree;
    };
    const Copy& stored(bool predecessor) const { return predecessor ? m_previous : m_item; }
    void validateStored(bool predecessor, const CancelToken& token) const;
    Location m_folder;
    std::string m_name;
    Copy m_item, m_previous;
  };
} // namespace luciole
