#pragma once

#include <gio/gio.h>
#include <span>
#include <string>

namespace process::gio {
  // A null app selects the default handler for a single URI.
  [[nodiscard]] bool
  launch(GAppInfo* app, std::span<const std::string> uris, const std::string& activationToken, GError** error);
  inline constexpr char kOption[] = "--session-open";
  int runScoped(std::span<char* const> args);
} // namespace process::gio
