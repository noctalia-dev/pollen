#include "shell/desktop/icons/desktop_icon_layout.h"

#include "config/atomic_file.h"
#include "core/log.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <ranges>
#include <utility>
#include <vector>

namespace {
  constexpr Logger kLog("desktop-icon-layout");
}

DesktopIconLayout::DesktopIconLayout(std::filesystem::path statePath) : m_statePath(std::move(statePath)) {
  std::ifstream input(m_statePath);
  if (!input) {
    return;
  }
  const auto saved = nlohmann::json::parse(input, nullptr, false);
  if (!saved.is_object()) {
    kLog.warn("invalid desktop icon layout in '{}'", m_statePath.string());
    return;
  }
  const auto valid = [](const nlohmann::json& n) {
    return n.is_number_unsigned() && n.get<std::uint64_t>() <= std::numeric_limits<int>::max();
  };
  for (const auto& [key, value] : saved.items()) {
    if (value.is_array()
        && (value.size() == 2 || (value.size() == 3 && value[2].is_string()))
        && valid(value[0])
        && valid(value[1])) {
      m_saved.emplace(
          StringUtils::urlDecode(key),
          Position{
              {value[0].get<int>(), value[1].get<int>()},
              value.size() == 3 ? value[2].get<std::string>() : std::string{}
          }
      );
    }
  }
}

void DesktopIconLayout::save() const {
  auto entries = nlohmann::json::object();
  for (const auto& [path, position] : m_saved) {
    // Filesystem paths can contain bytes that are not valid UTF-8 in JSON.
    auto& entry = entries[StringUtils::urlEncode(path.native())];
    entry = {position.cell.column, position.cell.row};
    if (!position.output.empty()) {
      entry.push_back(position.output);
    }
  }
  if (m_statePath.empty() || !writeTextFileAtomic(m_statePath, entries.dump(), FileUtils::privateFileMode())) {
    kLog.warn("could not save desktop icon positions to '{}'", m_statePath.string());
  }
}

void DesktopIconLayout::renamed(const std::filesystem::path& from, const std::filesystem::path& to, Cell cell) {
  if (from == to && m_saved.contains(from)) {
    return;
  }
  auto previous = m_saved.extract(from);
  m_saved.insert_or_assign(to, previous.empty() ? Position{cell, {}} : std::move(previous.mapped()));
  save();
}

bool DesktopIconLayout::Grid::fits(Cell cell) const {
  return cell.column >= 0 && cell.column < m_columns && cell.row >= 0 && cell.row < m_rows;
}

void DesktopIconLayout::Grid::navigate(KeybindAction action, Selection& selection, int& firstColumn, bool rtl) const {
  if (action == KeybindAction::Cancel || action == KeybindAction::SelectAll) {
    selection.clear();
    if (action == KeybindAction::SelectAll) {
      for (const auto& [cell, index] : m_slots) {
        selection.insert(selection.end(), cell);
      }
    }
    return;
  }
  if (m_slots.empty()) {
    return;
  }
  auto target = m_slots.lower_bound({firstColumn, 0});
  if (target == m_slots.end()) {
    target = m_slots.begin();
  }
  if (action == KeybindAction::TabPrevious) {
    target = m_slots.lower_bound(selection.empty() ? Cell{firstColumn + m_visibleColumns, 0} : *selection.begin());
    target = std::prev(target == m_slots.begin() ? m_slots.end() : target);
  } else if (action == KeybindAction::TabNext) {
    if (!selection.empty()) {
      target = m_slots.upper_bound(*selection.rbegin());
      if (target == m_slots.end()) {
        target = m_slots.begin();
      }
    }
  } else if (selection.size() == 1) {
    const auto from = *selection.begin();
    const bool horizontal = action == KeybindAction::Left || action == KeybindAction::Right;
    const bool forward = horizontal ? (action == KeybindAction::Right) != rtl : action == KeybindAction::Down;
    // Prefer a straight line across gaps. Fall back to the closest row or column on sparse desktops.
    auto best = std::pair{std::numeric_limits<int>::max(), std::numeric_limits<int>::max()};
    target = m_slots.find(from);
    for (auto it = m_slots.begin(); it != m_slots.end(); ++it) {
      const int dx = it->first.column - from.column;
      const int dy = it->first.row - from.row;
      const int along = horizontal ? dx : dy;
      if (along == 0 || (along > 0) != forward) {
        continue;
      }
      const auto score = std::pair{std::abs(horizontal ? dy : dx), std::abs(along)};
      if (score < best) {
        best = score;
        target = it;
      }
    }
  }
  if (target != m_slots.end()) {
    const auto cell = target->first;
    selection = {cell};
    firstColumn = std::clamp(firstColumn, cell.column - m_visibleColumns + 1, cell.column);
  }
}

bool DesktopIconLayout::setOutputs(std::vector<std::string> outputs, const std::string& preferred) {
  const auto resolved = outputs.empty() || std::ranges::contains(outputs, preferred) ? preferred : outputs.front();
  if (m_outputs == outputs && m_preferred == resolved) {
    return false;
  }
  m_outputs = std::move(outputs);
  m_preferred = resolved;
  return true;
}

void DesktopIconLayout::created(std::span<const std::filesystem::path> paths, const std::string& output, int x, int y) {
  for (const auto& path : paths) {
    if (!path.filename().native().starts_with('.')) {
      m_pending.insert_or_assign(path, Pending{output, x, y});
    }
  }
}

void DesktopIconLayout::arrange(
    Grid& grid, std::span<const DesktopFile> files, int columns, int rows, Viewport viewport, bool locked
) {
  std::vector<std::size_t> pinned;
  std::vector<std::size_t> local;
  std::vector<std::size_t> displaced;
  std::vector<std::size_t> created;
  for (std::size_t i = 0; i < files.size(); ++i) {
    if (const auto pending = m_pending.find(files[i].path); pending != m_pending.end()) {
      const auto& output = pending->second.output;
      if (output == grid.m_output || (grid.m_output == m_preferred && !std::ranges::contains(m_outputs, output))) {
        created.push_back(i);
      }
      continue;
    }
    const auto it = m_saved.find(files[i].path);
    if (it != m_saved.end() && it->second.output == grid.m_output && !it->second.output.empty()) {
      pinned.push_back(i);
    } else if (grid.m_output == m_preferred) {
      if (it == m_saved.end() || it->second.output.empty()) {
        local.push_back(i);
      } else if (!std::ranges::contains(m_outputs, it->second.output)) {
        displaced.push_back(i);
      }
    }
  }

  grid.m_rows = std::max(rows, 1);
  grid.m_visibleColumns = std::max(columns, 1);
  const int count = static_cast<int>(pinned.size() + local.size() + displaced.size() + created.size());
  grid.m_columns = std::max(grid.m_visibleColumns, (count + grid.m_rows - 1) / grid.m_rows);
  grid.m_slots.clear();

  // Reserve explicit drops first. A disconnected screen borrows only the remaining space.
  std::vector<std::size_t> unplaced;
  const auto reserve = [&](std::size_t i) {
    const auto it = m_saved.find(files[i].path);
    if (it == m_saved.end() || !grid.fits(it->second.cell) || !grid.m_slots.emplace(it->second.cell, i).second) {
      unplaced.push_back(i);
    }
  };
  std::ranges::for_each(pinned, reserve);
  std::ranges::for_each(local, reserve);
  unplaced.append_range(displaced);
  Cell next;
  const auto nextFree = [&] {
    while (grid.m_slots.contains(next)) {
      if (++next.row == grid.m_rows) {
        next.row = 0;
        ++next.column;
      }
    }
    return next;
  };
  bool changed = !created.empty();
  for (const auto i : unplaced) {
    const auto cell = nextFree();
    grid.m_slots.emplace(cell, i);
    // Reserve automatic placements without replacing positions temporarily displaced by a resize.
    if (locked && m_saved.try_emplace(files[i].path, Position{cell, {}}).second) {
      changed = true;
    }
  }
  // The first file on an empty desktop creates the grid. Resolve the click only once its geometry is known.
  for (const auto i : created) {
    const auto& path = files[i].path;
    const auto target = m_pending.extract(path);
    const auto& point = target.mapped();
    const float x = static_cast<float>(point.x) - viewport.left;
    const float dx = (viewport.rtl ? viewport.width - x : x) - viewport.cellWidth / 2;
    const float dy = static_cast<float>(point.y) - viewport.top - viewport.cellHeight / 2;
    const int first = std::clamp(viewport.firstColumn, 0, grid.maxScroll());
    const auto offset = grid.snap(
        nullptr, {{0, 0}}, first, dx + static_cast<float>(first) * viewport.cellWidth, dy, viewport.cellWidth,
        viewport.cellHeight
    );
    const auto cell = offset ? *offset : nextFree();
    grid.m_slots.emplace(cell, i);
    m_saved[path] = {cell, point.output == m_preferred ? "" : point.output};
  }
  if (changed) {
    saveCurrent(files);
  }
}

void DesktopIconLayout::arrangeByName(const Grid& grid, std::span<const DesktopFile> files) {
  // DesktopFolder already orders files by display name, folders first.
  auto indices = grid.m_slots | std::views::values | std::ranges::to<std::vector>();
  std::ranges::sort(indices);
  Cell next;
  for (const auto index : indices) {
    auto& saved = m_saved[files[index].path];
    // Displaced icons fill the gaps in order, keeping their home cells for reconnection.
    if (saved.output.empty() || saved.output == grid.m_output) {
      saved.cell = next;
    }
    if (++next.row == grid.m_rows) {
      next.row = 0;
      ++next.column;
    }
  }
  saveCurrent(files);
}

std::optional<DesktopIconCell> DesktopIconLayout::Grid::snap(
    const Grid* source, const Selection& selection, int firstColumn, float dx, float dy, float width, float height
) const {
  if (selection.empty()) {
    return std::nullopt;
  }
  const auto origin = *selection.begin();
  const auto available = [&](Cell target) {
    return fits(target)
        && target.column >= firstColumn
        && target.column < firstColumn + m_visibleColumns
        && (!m_slots.contains(target) || (source == this && selection.contains(target)));
  };
  std::optional<Cell> best;
  float distance = std::numeric_limits<float>::max();
  for (int column = firstColumn; column < firstColumn + m_visibleColumns; ++column) {
    for (int row = 0; row < m_rows; ++row) {
      const Cell offset{column - origin.column, row - origin.row};
      const float x = static_cast<float>(offset.column) * width - dx;
      const float y = static_cast<float>(offset.row) * height - dy;
      const float candidate = x * x + y * y;
      if (candidate < distance && std::ranges::all_of(selection, [&](Cell cell) { return available(cell + offset); })) {
        best = offset;
        distance = candidate;
      }
    }
  }
  return best;
}

bool DesktopIconLayout::move(
    std::span<const DesktopFile> files, Grid& source, Grid& destination, const Selection& selection, Cell offset
) {
  const bool crossing = &source != &destination;
  if ((!crossing && offset == Cell{}) || selection.empty()) {
    return false;
  }
  for (const auto cell : selection) {
    const auto target = cell + offset;
    if (!source.m_slots.contains(cell)
        || !destination.fits(target)
        || (destination.m_slots.contains(target) && (crossing || !selection.contains(target)))) {
      return false;
    }
  }

  // Remove the whole selection before inserting it so a group can slide over its own cells.
  std::map<Cell, std::size_t> moved;
  for (const auto cell : selection) {
    const auto index = source.m_slots.at(cell);
    source.m_slots.erase(cell);
    const auto target = cell + offset;
    moved.emplace(target, index);
    auto& saved = m_saved[files[index].path];
    saved.cell = target;
    if (crossing) {
      saved.output = destination.m_output;
    }
  }

  const auto remember = [&](const Grid& grid) {
    for (const auto& [cell, index] : grid.m_slots) {
      auto& saved = m_saved[files[index].path];
      if ((saved.output.empty() || saved.output == grid.m_output) && grid.fits(saved.cell)) {
        saved.cell = cell;
      }
    }
  };
  remember(source);
  if (crossing) {
    remember(destination);
  }
  destination.m_slots.merge(moved);
  saveCurrent(files);
  return true;
}

void DesktopIconLayout::saveCurrent(std::span<const DesktopFile> files) {
  std::set<std::filesystem::path> paths;
  for (const auto& file : files) {
    paths.insert(file.path);
  }
  std::erase_if(m_saved, [&](const auto& entry) { return !paths.contains(entry.first); });
  save();
}
