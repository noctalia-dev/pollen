#pragma once

#include <cstdint>
#include <map>
#include <sdbus-c++/Types.h>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// Stateless decoding of org.kde.StatusNotifierItem properties.
namespace tray {

  using ItemProperties = std::map<std::string, sdbus::Variant>;
  using IconPixmapTuple = std::tuple<std::int32_t, std::int32_t, std::vector<std::uint8_t>>;

  // Process name from /proc (argv0, else exe), skipping generic interpreters; empty when unknown.
  [[nodiscard]] std::string processNameForPid(std::uint32_t pid);
  // Candidate application names derived from an item object path.
  [[nodiscard]] std::vector<std::string> pathNameHints(std::string_view objectPath);

  [[nodiscard]] std::string
  itemPropertyString(const ItemProperties& properties, std::string_view propertyName, std::string fallback);
  [[nodiscard]] std::vector<IconPixmapTuple> itemIconPixmaps(
      const ItemProperties& properties, std::string_view propertyName, const std::vector<IconPixmapTuple>& fallback
  );
  // ToolTip title and description.
  [[nodiscard]] std::pair<std::string, std::string>
  itemToolTipText(const ItemProperties& properties, std::string fallbackTitle, std::string fallbackDescription);
  // Picks the largest valid pixmap; clears the outputs and returns false when none is usable.
  bool pickBestPixmap(
      const std::vector<IconPixmapTuple>& pixmaps, std::vector<std::uint8_t>& outArgb, std::int32_t& outW,
      std::int32_t& outH
  );

} // namespace tray
