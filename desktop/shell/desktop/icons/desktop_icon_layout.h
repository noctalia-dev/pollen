#pragma once

#include "core/input/keybind_action.h"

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

  struct Viewport {
    float left;
    float top;
    float width;
    float cellWidth;
    float cellHeight;
    int firstColumn;
    bool rtl;
  };

  class Grid {
  public:
    explicit Grid(std::string output) : m_output(std::move(output)) {}
    const auto& slots() const { return m_slots; }
    int maxScroll() const { return m_columns - m_visibleColumns; }
    void navigate(KeybindAction action, Selection& selection, int& firstColumn, bool rtl) const;
    std::optional<Cell> snap(
        const Grid* source, const Selection& selection, int firstColumn, float dx, float dy, float width, float height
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
  void created(std::span<const std::filesystem::path> paths, const std::string& output, int x, int y);
  void arrange(
      Grid& grid, std::span<const DesktopFile> files, int columns, int rows,
      Viewport viewport = {0, 0, 0, 1, 1, 0, false}, bool locked = false
  );
  void arrangeByName(const Grid& grid, std::span<const DesktopFile> files);
  [[nodiscard]] bool
  move(std::span<const DesktopFile> files, Grid& source, Grid& destination, const Selection& selection, Cell offset);

private:
  struct Position {
    Cell cell;
    std::string output; // Empty for icons following the preferred display.
  };
  struct Pending {
    std::string output;
    int x;
    int y;
  };

  void save() const;
  void saveCurrent(std::span<const DesktopFile> files);

  std::filesystem::path m_statePath;
  std::map<std::filesystem::path, Position> m_saved;
  std::map<std::filesystem::path, Pending> m_pending;
  std::vector<std::string> m_outputs;
  std::string m_preferred;
};
