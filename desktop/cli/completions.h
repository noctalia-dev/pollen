#pragma once

#include <span>
#include <string_view>

namespace pollen::desktop::cli {

  // The last word is the partial at the cursor. Exit 2 delegates paths to the shell, 3 command names.
  int completeWords(std::span<const std::string_view> words);

} // namespace pollen::desktop::cli
