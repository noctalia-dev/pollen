#pragma once

#include <compare>
#include <filesystem>
#include <map>
#include <set>
#include <span>

struct DesktopFile;

struct DesktopIconCell {
  int column = 0;
  int row = 0;
  auto operator<=>(const DesktopIconCell&) const = default;

  DesktopIconCell operator+(DesktopIconCell offset) const { return {column + offset.column, row + offset.row}; }
};

class DesktopIconLayout {
public:
  using Cell = DesktopIconCell;
  using Selection = std::set<Cell>;

  explicit DesktopIconLayout(std::filesystem::path statePath);
  void arrange(std::span<const DesktopFile> files, int columns, int rows);
  const auto& slots() const { return m_slots; }
  int maxScroll() const { return m_columns - m_visibleColumns; }

  Cell snap(const Selection& selection, int firstColumn, float dx, float dy, float width, float height) const;
  [[nodiscard]] bool move(std::span<const DesktopFile> files, const Selection& selection, Cell offset);

private:
  bool fits(Cell cell) const;
  void save() const;

  std::filesystem::path m_statePath;
  std::map<std::filesystem::path, Cell> m_saved;
  std::map<Cell, std::size_t> m_slots;
  int m_visibleColumns = 0;
  int m_columns = 0;
  int m_rows = 0;
};
