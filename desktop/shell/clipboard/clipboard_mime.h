#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Which clipboard flavours Pollen Desktop reads, offers and stores.
namespace clipboard_mime {

  [[nodiscard]] bool isText(std::string_view mimeType);
  [[nodiscard]] bool advertisesPasswordHint(const std::vector<std::string>& mimeTypes);
  // The flavour to read for history and adoption, or empty when none is supported.
  [[nodiscard]] std::string preferred(const std::vector<std::string>& offered);
  // Only one flavour of the selection is stored, and every advertised type is
  // served from that same buffer, so the offer must not claim types the payload
  // cannot actually satisfy; text aliases are the one safe widening.
  [[nodiscard]] std::vector<std::string> offeredFor(const std::string& dataMimeType);
  [[nodiscard]] std::size_t maxEntryBytes(std::string_view mimeType);
  // A short read is indistinguishable from a complete one at the protocol level:
  // there is no length, and a writer that dies mid-transfer just closes the pipe.
  // Re-offering truncated bytes would hand every paste target a corrupt file, so
  // formats that say where they end are checked before the shell adopts them.
  [[nodiscard]] bool looksComplete(std::string_view mimeType, std::span<const std::uint8_t> data);
  // ".img" when the type is not a known image.
  [[nodiscard]] std::string_view imageFileExtension(std::string_view mimeType);

} // namespace clipboard_mime
