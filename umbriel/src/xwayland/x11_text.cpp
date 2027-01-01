#include "xwayland/x11_text.h"

#include <glib.h>
#include <string_view>

namespace umbriel {

  std::optional<std::string> x11Text(const char* text) {
    if (text == nullptr) {
      return std::nullopt;
    }
    if (g_utf8_validate(text, -1, nullptr) != FALSE) {
      return text;
    }
    std::string decoded;
    for (const char c : std::string_view(text)) {
      const auto byte = static_cast<unsigned char>(c);
      if (byte < 0x80U) {
        decoded += c;
      } else {
        decoded += static_cast<char>(0xC0U | (byte >> 6U));
        decoded += static_cast<char>(0x80U | (byte & 0x3FU));
      }
    }
    return decoded;
  }

} // namespace umbriel
