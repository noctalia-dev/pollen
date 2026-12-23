#pragma once

#include <string>
#include <string_view>

struct ClipboardEntry;

namespace clipboard_entry_text {

  // One line naming the entry. The filter matches against it.
  [[nodiscard]] std::string title(const ClipboardEntry& entry);
  [[nodiscard]] bool isLink(std::string_view text);

} // namespace clipboard_entry_text
