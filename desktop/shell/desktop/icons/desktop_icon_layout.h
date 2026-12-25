#pragma once

#include <compare>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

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

  class Grid {
  public:
    explicit Grid(std::string output) : m_output(std::move(output)) {}
    const auto& slots() const { return m_slots; }
    int maxScroll() const { return m_columns - m_visibleColumns; }
    std::optional<Cell> snap(
        const Grid& source, const Selection& selection, int firstColumn, float dx, float dy, float width, float height
    ) const;

  private:
    friend class DesktopIconLayout;
    bool fits(Cell cell) const;
    std::string m_output;
    std::map<Cell, std::size_t> m_slots;
    int m_visibleColumns = 0;
    int m_columns = 0;
    int m_rows = 0;
  };

  explicit DesktopIconLayout(std::filesystem::path statePath);
  bool setOutputs(std::vector<std::string> outputs, const std::string& preferred);
  void renamed(const std::filesystem::path& from, const std::filesystem::path& to, Cell cell);
  void arrange(Grid& grid, std::span<const DesktopFile> files, int columns, int rows) const;
  [[nodiscard]] bool
  move(std::span<const DesktopFile> files, Grid& source, Grid& destination, const Selection& selection, Cell offset);

private:
  struct Position {
    Cell cell;
    std::string output; // Empty until the icon is dragged between displays.
  };

  void save() const;

  std::filesystem::path m_statePath;
  std::map<std::filesystem::path, Position> m_saved;
  std::vector<std::string> m_outputs;
  std::string m_preferred;
};
