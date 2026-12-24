#pragma once

#include "pollen-desktop-ipc/qt.h"

#include <optional>
#include <string>

namespace pollen::desktop::theme {
  class QtColorScheme {
  public:
    void apply(const std::string& id);
    ipc::qt::Catalog catalog() const;

  private:
    std::optional<std::string> m_published;
    bool m_failed = false;
  };
} // namespace pollen::desktop::theme
