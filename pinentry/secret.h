#pragma once

#include "ui/controls/input/edit_buffer.h"

#include <assuan.h>
#include <cstddef>
#include <string_view>

namespace pollen::pinentry {
  // The protocol also constructs lines containing the password. Use the same allocation policy for both.
  gpg_error_t createContext(assuan_context_t* context);

  class Secret final : public EditBuffer::PasswordStorage {
  public:
    Secret() = default;
    ~Secret() override;
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;

    void replace(std::size_t start, std::size_t end, std::string_view text) override;
    std::string_view value() const { return {m_data ? m_data : "", m_size}; }

  private:
    char* m_data = nullptr;
    std::size_t m_size = 0;
    std::size_t m_capacity = 0;
  };
} // namespace pollen::pinentry
