#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

using FcConfig = struct _FcConfig;

namespace text {

  // Register a font file so its family becomes available to Pango through fontConfig(). Idempotent: registering the
  // same path twice is a no-op. Returns the resolved font family name, or an empty string on failure (logged). Bumps
  // fontConfigGeneration() on the first registration of a path. Safe to call from any thread.
  std::string registerFontFile(const std::filesystem::path& path);

  // The fontconfig configuration with every registered font, for all font queries; null (fontconfig's own
  // default) until one is registered. A published configuration never changes: registering builds a new one,
  // because fontconfig may move a font list that another thread, Pango's included, is reading.
  std::shared_ptr<FcConfig> fontConfig();

  // Monotonically increasing counter bumped whenever a new font file is
  // registered. Font maps and text caches compare against a cached value to know
  // when to refresh, so a font loaded by any surface becomes visible to all.
  std::uint64_t fontConfigGeneration();

} // namespace text
