#pragma once

#include "model/details_column_table.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace luciole {
  inline constexpr std::array<int, 9> kGridIconSizes{32, 48, 64, 80, 96, 128, 160, 192, 256};
  inline constexpr int kDefaultGridIconSize = 96;
  inline constexpr std::array<int, 8> kRowIconSizes{16, 20, 24, 28, 32, 40, 48, 64};
  inline constexpr int kDefaultListIconSize = 32;
  inline constexpr int kMinSidebarWidth = 160;
  inline constexpr int kMaxSidebarWidth = 400;
  inline constexpr int kDefaultSidebarWidth = 206;
  // Items the Size column and preview count per folder before showing a partial total; 0 counts every item.
  inline constexpr std::array<int, 5> kFolderSizeLimits{10000, 100000, 1000000, 10000000, 0};
  inline constexpr int kDefaultFolderSizeLimit = 1000000;
  constexpr std::size_t folderSizeItemLimit(int setting) {
    return setting > 0 ? static_cast<std::size_t>(setting) : std::numeric_limits<std::size_t>::max();
  }
  // Items Disk Usage scans before showing a partial result; 0 scans every item. Each item stays in memory while
  // the view is open, so the default keeps a scan to a few hundred megabytes.
  inline constexpr std::array<int, 6> kDiskUsageLimits{10000, 100000, 1000000, 2000000, 10000000, 0};
  inline constexpr int kDefaultDiskUsageLimit = 2000000;
  constexpr std::size_t diskUsageItemLimit(int setting) { return folderSizeItemLimit(setting); }
  enum class ViewMode : std::uint8_t { List, Grid, Miller };
  enum class ViewDensity : std::uint8_t { Compact, Comfortable };
  enum class FilenameTruncation : std::uint8_t { Middle, End };
  enum class DateFormat : std::uint8_t { Iso, Friendly, Relative };
  enum class TimeFormat : std::uint8_t { Hour24, Hour12 };
  struct IconCaptions {
    bool size = false;
    bool type = false;
    bool modified = false;
    int count() const { return static_cast<int>(size) + static_cast<int>(type) + static_cast<int>(modified); }
    bool operator==(const IconCaptions&) const = default;
  };
  struct BrowsePresentation {
    ViewDensity density = ViewDensity::Compact;
    IconCaptions captions;
    bool showEmblems = true;
    bool selectionGutters = true; // Visible gaps between adjacent selected tiles.
    FilenameTruncation filenameTruncation = FilenameTruncation::Middle;
    DateFormat dateFormat = DateFormat::Iso;
    TimeFormat timeFormat = TimeFormat::Hour24;
    bool thumbnailCheckerboard = true; // Checkerboard behind transparent areas of thumbnails.
    bool operator==(const BrowsePresentation&) const = default;
  };
  enum class ActivationMode : std::uint8_t { SingleClick, DoubleClick };
  enum class TypingMode : std::uint8_t { Search, Typeahead, Filter };
  enum class DropAction : std::uint8_t { Menu, Copy, Move };
  // Where a file picker opens when the requesting application suggests no folder.
  enum class ChooserStartFolder : std::uint8_t { Home, Last };
  // Which colors.toml table the palette comes from; Auto follows the desktop theme's current mode.
  enum class ColorScheme : std::uint8_t { Auto, Dark, Light };
  // When the toolbar shows the File Operations button; Busy keeps it while a job runs or a failed one is listed.
  enum class OperationsButton : std::uint8_t { Always, Busy, Never };
  inline constexpr std::size_t kDetailsColumnCount = 0
#define X(Kind, field, name, label, glyph, defaultWidth, shown) +1
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
      ;
  // Complete column allocations, including the gap after their contents. Zero
  // is the automatic Name width; metadata always has an explicit allocation.
  using DetailsColumnWidths = std::array<int, kDetailsColumnCount + 1>;
  inline constexpr DetailsColumnWidths kDefaultDetailsColumnWidths{
      0, // Name
#define X(Kind, field, name, label, glyph, defaultWidth, shown) defaultWidth,
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline constexpr std::array<std::string_view, kDetailsColumnCount + 1> kDetailsColumnWidthKeys{
      "name_column_width",
#define X(Kind, field, name, label, glyph, defaultWidth, shown) name "_column_width",
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline int minimumDetailsColumnWidth(std::size_t index) { return index == 0 ? 160 : 64; }
  inline int maximumDetailsColumnWidth(std::size_t index) { return index == 0 ? 16384 : 2048; }
  inline bool validDetailsColumnWidth(std::size_t index, int width) {
    return index < kDefaultDetailsColumnWidths.size()
        && ((index == 0 && width == 0)
            || (width >= minimumDetailsColumnWidth(index) && width <= maximumDetailsColumnWidth(index)));
  }
  struct DetailsColumnVisibility {
#define X(Kind, field, name, label, glyph, defaultWidth, shown) bool field = shown;
    LUCIOLE_DETAILS_COLUMNS(X)
#undef X
    bool operator==(const DetailsColumnVisibility&) const = default;
  };
  enum class DetailsColumn : std::uint8_t {
#define X(Kind, field, name, label, glyph, defaultWidth, shown) Kind,
    LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  constexpr bool mediaColumn(DetailsColumn column) { return column >= DetailsColumn::Dimensions; }
  using DetailsColumnOrder = std::array<DetailsColumn, kDetailsColumnCount>;
  inline constexpr DetailsColumnOrder kDefaultDetailsColumnOrder{
#define X(Kind, field, name, label, glyph, defaultWidth, shown) DetailsColumn::Kind,
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline bool validDetailsColumnOrder(DetailsColumnOrder order) {
    std::ranges::sort(order);
    return order == kDefaultDetailsColumnOrder;
  }
  inline constexpr std::array<std::string_view, kDetailsColumnCount> kDetailsColumnNames{
#define X(Kind, field, name, label, glyph, defaultWidth, shown) name,
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline constexpr std::array<std::string_view, kDetailsColumnCount> kDetailsColumnLabelKeys{
#define X(Kind, field, name, label, glyph, defaultWidth, shown) label,
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline constexpr std::array<std::string_view, kDetailsColumnCount> kDetailsColumnGlyphs{
#define X(Kind, field, name, label, glyph, defaultWidth, shown) glyph,
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  inline std::string_view detailsColumnName(DetailsColumn column) {
    const auto index = static_cast<std::size_t>(column);
    return index < kDetailsColumnNames.size() ? kDetailsColumnNames[index] : std::string_view{};
  }
  inline std::string_view detailsColumnLabelKey(DetailsColumn column) {
    const auto index = static_cast<std::size_t>(column);
    return index < kDetailsColumnLabelKeys.size() ? kDetailsColumnLabelKeys[index] : std::string_view{};
  }
  constexpr std::string_view detailsColumnGlyph(DetailsColumn column) {
    const auto index = static_cast<std::size_t>(column);
    return index < kDetailsColumnGlyphs.size() ? kDetailsColumnGlyphs[index] : std::string_view{};
  }
  inline std::optional<DetailsColumn> detailsColumnFromName(std::string_view name) {
    for (const auto column : kDefaultDetailsColumnOrder) {
      if (detailsColumnName(column) == name) {
        return column;
      }
    }
    return std::nullopt;
  }
  inline bool& detailsColumnFlag(DetailsColumnVisibility& visibility, DetailsColumn column) {
    switch (column) {
#define X(Kind, field, name, label, glyph, defaultWidth, shown)                                                        \
  case DetailsColumn::Kind:                                                                                            \
    return visibility.field;
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
    }
    std::unreachable();
  }
  inline bool detailsColumnVisible(DetailsColumnVisibility visibility, DetailsColumn column) {
    return detailsColumnFlag(visibility, column);
  }
  inline DetailsColumnVisibility allDetailsColumns() {
    DetailsColumnVisibility result;
    for (const auto column : kDefaultDetailsColumnOrder) {
      detailsColumnFlag(result, column) = true;
    }
    return result;
  }
  inline std::optional<DetailsColumnOrder>
  moveDetailsColumn(DetailsColumnOrder order, DetailsColumn column, int direction, DetailsColumnVisibility visible) {
    if (!validDetailsColumnOrder(order)
        || (direction != -1 && direction != 1)
        || !detailsColumnVisible(visible, column)) {
      return std::nullopt;
    }
    auto* const found = std::ranges::find(order, column);
    if (found == order.end()) {
      return std::nullopt;
    }
    const auto source = found - order.begin();
    for (auto target = source + direction; target >= 0 && target < static_cast<std::ptrdiff_t>(order.size());
         target += direction) {
      if (detailsColumnVisible(visible, order[static_cast<std::size_t>(target)])) {
        std::swap(order[static_cast<std::size_t>(source)], order[static_cast<std::size_t>(target)]);
        return order;
      }
    }
    return std::nullopt;
  }
  inline std::optional<DetailsColumnOrder>
  insertDetailsColumnBefore(DetailsColumnOrder order, DetailsColumn column, std::optional<DetailsColumn> before) {
    if (!validDetailsColumnOrder(order)
        || !std::ranges::contains(order, column)
        || (before && !std::ranges::contains(order, *before))) {
      return std::nullopt;
    }
    if (before == column) {
      return order;
    }
    DetailsColumnOrder result{};
    std::size_t index = 0;
    for (const auto candidate : order) {
      if (candidate == column) {
        continue;
      }
      if (before == candidate) {
        result[index++] = column;
      }
      result[index++] = candidate;
    }
    if (!before) {
      result[index] = column;
    }
    return result;
  }
  // Name, then every column in table order.
  enum class SortField : std::uint8_t {
    Name,
#define X(Kind, field, name, label, glyph, defaultWidth, shown) Kind,
    LUCIOLE_DETAILS_COLUMNS(X)
#undef X
  };
  enum class Grouping : std::uint8_t { None, Type, Modified };
  constexpr SortField detailsColumnSort(DetailsColumn column) {
    return static_cast<SortField>(std::to_underlying(column) + 1);
  }
  // The column a field sorts; nullopt for Name.
  constexpr std::optional<DetailsColumn> sortFieldColumn(SortField field) {
    return field == SortField::Name ? std::nullopt
                                    : std::optional(static_cast<DetailsColumn>(std::to_underlying(field) - 1));
  }
  inline std::string_view sortFieldLabelKey(SortField field) {
    const auto column = sortFieldColumn(field);
    return column ? detailsColumnLabelKey(*column) : "common.name";
  }
  constexpr std::string_view sortFieldGlyph(SortField field) {
    const auto column = sortFieldColumn(field);
    return column ? detailsColumnGlyph(*column) : "text-caption";
  }
  struct SortOptions {
    SortField field = SortField::Name;
    bool descending = false;
    bool directoriesFirst = true;
    bool hiddenLast = false;
    Grouping grouping = Grouping::None;
    bool operator==(const SortOptions&) const = default;
  };

  // A folder's own sort and view mode; an unset field follows the global default. The mode is List or Grid:
  // column view is a window-wide mode.
  struct FolderView {
    std::optional<SortOptions> sort;
    std::optional<ViewMode> mode;
    bool empty() const { return !sort && !mode; }
    bool operator==(const FolderView&) const = default;
  };

  struct FilterOptions {
    bool showHidden = false;
    std::string text; // Literal substring of the display name, folded and normalized.
    bool showBackups = true;
    bool operator==(const FilterOptions&) const = default;
  };
} // namespace luciole
