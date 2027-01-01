#pragma once

#include <optional>
#include <string>

namespace umbriel {

  // Window text from an X11 property as UTF-8. STRING properties hold Latin-1, though many clients put UTF-8 in them,
  // and wlroots drops the property type: text that is not valid UTF-8 is read as Latin-1. Null stays absent.
  std::optional<std::string> x11Text(const char* text);

} // namespace umbriel
