#include "shell/desktop/icons/desktop_icon_layout.h"

#include "config/atomic_file.h"
#include "core/log.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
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
    if (value.is_array() && value.size() == 2 && valid(value[0]) && valid(value[1])) {
      m_saved.emplace(StringUtils::urlDecode(key), Cell{value[0].get<int>(), value[1].get<int>()});
    }
  }
}

void DesktopIconLayout::save() const {
  auto entries = nlohmann::json::object();
  for (const auto& [path, cell] : m_saved) {
    // Filesystem paths can contain bytes that are not valid UTF-8 in JSON.
    entries[StringUtils::urlEncode(path.native())] = {cell.column, cell.row};
  }
  if (m_statePath.empty() || !writeTextFileAtomic(m_statePath, entries.dump(), FileUtils::privateFileMode())) {
    kLog.warn("could not save desktop icon positions to '{}'", m_statePath.string());
  }
}

bool DesktopIconLayout::fits(Cell cell) const {
  return cell.column >= 0 && cell.column < m_columns && cell.row >= 0 && cell.row < m_rows;
}

void DesktopIconLayout::arrange(std::span<const DesktopFile> files, int columns, int rows) {
  m_rows = std::max(rows, 1);
  m_visibleColumns = std::max(columns, 1);
  m_columns = std::max(m_visibleColumns, (static_cast<int>(files.size()) + m_rows - 1) / m_rows);
  m_slots.clear();

  // Reserve saved cells before filling gaps. A smaller output only changes this projection.
  std::vector<std::size_t> unplaced;
  for (std::size_t i = 0; i < files.size(); ++i) {
    const auto it = m_saved.find(files[i].path);
    if (it == m_saved.end() || !fits(it->second) || !m_slots.emplace(it->second, i).second) {
      unplaced.push_back(i);
    }
  }
  Cell next;
  for (const auto i : unplaced) {
    while (m_slots.contains(next)) {
      if (++next.row == m_rows) {
        next.row = 0;
        ++next.column;
      }
    }
    m_slots.emplace(next, i);
  }
}

DesktopIconCell DesktopIconLayout::snap(
    const Selection& selection, int firstColumn, float dx, float dy, float width, float height
) const {
  if (selection.empty()) {
    return {};
  }
  const auto origin = *selection.begin();
  const auto available = [&](Cell target) {
    return fits(target)
        && target.column >= firstColumn
        && target.column < firstColumn + m_visibleColumns
        && (!m_slots.contains(target) || selection.contains(target));
  };
  Cell best;
  float distance = dx * dx + dy * dy;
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

bool DesktopIconLayout::move(std::span<const DesktopFile> files, const Selection& selection, Cell offset) {
  if (offset == Cell{} || selection.empty()) {
    return false;
  }
  // Move the entire group at once. A destination can be another selected icon's old cell.
  std::map<Cell, std::size_t> slots;
  std::map<std::filesystem::path, Cell> positions;
  for (const auto& [cell, index] : m_slots) {
    const bool moving = selection.contains(cell);
    const auto target = moving ? cell + offset : cell;
    if (!fits(target) || !slots.emplace(target, index).second) {
      return false;
    }
    // Pin the other files too, but preserve their preferred cells on a temporarily smaller output.
    const auto& path = files[index].path;
    const auto saved = m_saved.find(path);
    positions.emplace(path, !moving && saved != m_saved.end() && !fits(saved->second) ? saved->second : target);
  }
  m_slots = std::move(slots);
  m_saved = std::move(positions);
  save();
  return true;
}
