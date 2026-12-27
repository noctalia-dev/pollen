#include "shell/desktop/icons/desktop_icon_layout.h"

#include "config/atomic_file.h"
#include "core/log.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <glib.h>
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
  if (const auto groups = saved.find("groups"); groups != saved.end() && groups->is_array()) {
    std::set<std::filesystem::path> seen;
    for (const auto& entry : *groups) {
      if (!entry.contains("name")
          || !entry["name"].is_string()
          || !entry.contains("members")
          || !entry["members"].is_array()) {
        continue;
      }
      DesktopIconGroup group{.name = entry["name"].get<std::string>()};
      std::set<std::filesystem::path> unique;
      for (const auto& member : entry["members"]) {
        if (member.is_string()) {
          std::filesystem::path path = StringUtils::urlDecode(member.get<std::string>());
          if (path.is_absolute() && !seen.contains(path) && unique.insert(path).second) {
            group.members.push_back(std::move(path));
          }
        }
      }
      if (!group.name.empty() && group.members.size() >= 2) {
        seen.merge(unique);
        m_groups.push_back(std::move(group));
      }
    }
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
  for (const auto& group : m_groups) {
    auto members = nlohmann::json::array();
    for (const auto& path : group.members) {
      members.push_back(StringUtils::urlEncode(path.native()));
    }
    entries["groups"].push_back({{"name", group.name}, {"members", std::move(members)}});
  }
  if (m_statePath.empty() || !writeTextFileAtomic(m_statePath, entries.dump(), FileUtils::privateFileMode())) {
    kLog.warn("could not save desktop icon positions to '{}'", m_statePath.string());
  }
}

void DesktopIconLayout::renamed(const std::filesystem::path& from, const std::filesystem::path& to, Cell cell) {
  if (from == to && m_saved.contains(from)) {
    return;
  }
  for (auto& group : m_groups) {
    if (auto member = std::ranges::find(group.members, from); member != group.members.end()) {
      if (member == group.members.begin()) {
        transferPosition(from, to);
      }
      *member = to;
      save();
      return;
    }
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
  if (m_preferred != resolved) {
    m_automatic.clear();
  }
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
  std::set<std::filesystem::path> hidden;
  for (const auto& group : m_groups) {
    hidden.insert(group.members.begin() + 1, group.members.end());
  }
  std::vector<std::size_t> pinned;
  std::vector<std::size_t> local;
  std::vector<std::size_t> automatic;
  std::vector<std::size_t> displaced;
  std::vector<std::size_t> created;
  for (std::size_t i = 0; i < files.size(); ++i) {
    if (hidden.contains(files[i].path)) {
      continue;
    }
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
      if (it == m_saved.end()) {
        automatic.push_back(i);
      } else if (it->second.output.empty()) {
        local.push_back(i);
      } else if (!std::ranges::contains(m_outputs, it->second.output)) {
        displaced.push_back(i);
      }
    }
  }

  grid.m_rows = std::max(rows, 1);
  grid.m_visibleColumns = std::max(columns, 1);
  const int count =
      static_cast<int>(pinned.size() + local.size() + automatic.size() + displaced.size() + created.size());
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

  // Keep the first scan in memory until a new item changes the layout (firstFreeCell).
  // Transient positions during a resize or monitor disconnect must not become permanent.
  const bool stable = grid.m_output == m_preferred && unplaced.empty() && displaced.empty();
  const bool hadAutomatic = !m_automatic.empty();
  bool added = false;
  for (const auto i : automatic) {
    const auto it = m_automatic.find(files[i].path);
    if (it == m_automatic.end()) {
      added = true;
    }
    if (!stable || it == m_automatic.end() || !grid.fits(it->second) || !grid.m_slots.emplace(it->second, i).second) {
      unplaced.push_back(i);
    }
  }
  if (grid.m_output == m_preferred) {
    m_automatic.clear();
  }
  unplaced.insert(unplaced.end(), displaced.begin(), displaced.end());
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
  }
  const bool persist = locked || (stable && added && hadAutomatic);
  for (const auto& [cell, index] : grid.m_slots) {
    const auto& path = files[index].path;
    if (m_saved.contains(path)) {
      continue;
    }
    if (persist) {
      m_saved.emplace(path, Position{cell, {}});
      changed = true;
    } else if (stable) {
      m_automatic.emplace(path, cell);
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
  if (m_groups.empty()) {
    std::ranges::sort(indices);
  } else {
    // Use the group's visible title for folder ordering even when its first member is a file.
    std::map<std::size_t, std::pair<bool, std::string>> keys;
    for (const auto index : indices) {
      const auto& file = files[index];
      const auto* item = group(file.path);
      const auto& name = item ? item->name : file.name;
      g_autofree char* key = g_utf8_collate_key_for_filename(name.c_str(), -1);
      keys.emplace(index, std::pair{!item && !file.directory, std::string(key)});
    }
    std::ranges::stable_sort(indices, {}, [&](std::size_t i) -> const auto& { return keys.at(i); });
  }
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

  remember(source, files);
  if (crossing) {
    remember(destination, files);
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

void DesktopIconLayout::remember(const Grid& grid, std::span<const DesktopFile> files) {
  for (const auto& [cell, index] : grid.m_slots) {
    auto& saved = m_saved[files[index].path];
    if ((saved.output.empty() || saved.output == grid.m_output) && grid.fits(saved.cell)) {
      saved.cell = cell;
    }
  }
}

// Only the first member occupies a desktop cell. Keep that cell when another member takes its place.
void DesktopIconLayout::transferPosition(const std::filesystem::path& from, const std::filesystem::path& to) {
  if (from != to) {
    auto old = m_saved.extract(from);
    if (!old.empty()) {
      m_saved.insert_or_assign(to, std::move(old.mapped()));
    }
  }
}

const DesktopIconGroup* DesktopIconLayout::group(const std::filesystem::path& path) const {
  for (const auto& item : m_groups) {
    if (item.members.front() == path) {
      return &item;
    }
  }
  return nullptr;
}

void DesktopIconLayout::reconcileFiles(std::span<const DesktopFile> files) {
  if (files.empty()) {
    m_automatic.clear();
  }
  if (m_groups.empty() && m_saved.empty()) {
    m_known.clear();
    return;
  }
  std::map<std::filesystem::path, Identity> current;
  std::map<Identity, std::filesystem::path> added;
  for (const auto& file : files) {
    const Identity id{file.device, file.inode};
    current.emplace(file.path, id);
    if (!m_groups.empty() && file.inode && !m_known.contains(file.path)) {
      added.emplace(id, file.path);
    }
  }
  bool changed = false;
  for (auto& item : m_groups) {
    const auto first = item.members.front();
    for (auto& path : item.members) {
      if (current.contains(path)) {
        continue;
      }
      changed = true;
      const auto previous = m_known.find(path);
      if (previous != m_known.end()) {
        auto renamed = added.extract(previous->second);
        if (!renamed.empty()) {
          path = std::move(renamed.mapped());
          continue;
        }
      }
      path.clear();
    }
    std::erase(item.members, std::filesystem::path{});
    if (!item.members.empty()) {
      transferPosition(first, item.members.front());
    }
  }
  std::erase_if(m_groups, [](const auto& item) { return item.members.size() < 2; });
  // A shortcut re-created later with the same filename is a new icon. Hidden group members are still files.
  const auto removed = std::erase_if(m_saved, [&](const auto& entry) { return !current.contains(entry.first); });
  if (m_groups.empty()) {
    m_known.clear();
  } else {
    m_known = std::move(current);
  }
  if (changed || removed) {
    save();
  }
}

bool DesktopIconLayout::combine(
    std::span<const DesktopFile> files, const Grid& source, const Selection& selection, const Grid& destination,
    Cell target, std::string name
) {
  if (selection.empty()
      || !destination.m_slots.contains(target)
      || (&source == &destination && selection.contains(target))) {
    return false;
  }
  const auto& anchor = files[destination.m_slots.at(target)].path;
  std::vector<std::filesystem::path> incoming;
  for (const auto cell : selection) {
    const auto it = source.m_slots.find(cell);
    if (it == source.m_slots.end() || group(files[it->second].path)) {
      return false;
    }
    incoming.push_back(files[it->second].path);
  }

  remember(source, files);
  if (&source != &destination) {
    remember(destination, files);
  }
  auto it = std::ranges::find_if(m_groups, [&](const auto& item) { return item.members.front() == anchor; });
  if (it == m_groups.end()) {
    m_groups.push_back({std::move(name), {anchor}});
    it = std::prev(m_groups.end());
  }
  it->members.insert(it->members.end(), incoming.begin(), incoming.end());
  reconcileFiles(files);
  saveCurrent(files);
  return true;
}

bool DesktopIconLayout::renameGroup(const DesktopIconGroup& group, std::string name) {
  const auto it = std::ranges::find(m_groups, group);
  if (it == m_groups.end() || name.empty()) {
    return false;
  }
  it->name = std::move(name);
  save();
  return true;
}

bool DesktopIconLayout::reorder(DesktopIconGroup& group, std::size_t from, std::size_t to) {
  const auto it = std::ranges::find(m_groups, group);
  if (it == m_groups.end() || from >= it->members.size() || to >= it->members.size() || from == to) {
    return false;
  }
  auto& members = it->members;
  auto path = std::move(members[from]);
  members.erase(members.begin() + static_cast<std::ptrdiff_t>(from));
  members.insert(members.begin() + static_cast<std::ptrdiff_t>(to), std::move(path));
  transferPosition(group.members.front(), members.front());
  group = *it;
  save();
  return true;
}

bool DesktopIconLayout::removeMember(const DesktopIconGroup& group, std::size_t index) {
  const auto it = std::ranges::find(m_groups, group);
  if (it == m_groups.end() || index >= it->members.size()) {
    return false;
  }
  const auto first = it->members.front();
  it->members.erase(it->members.begin() + static_cast<std::ptrdiff_t>(index));
  transferPosition(first, it->members.front());
  if (it->members.size() == 1) {
    m_groups.erase(it);
  }
  save();
  return true;
}

bool DesktopIconLayout::ungroup(const DesktopIconGroup& group) {
  const auto it = std::ranges::find(m_groups, group);
  if (it == m_groups.end()) {
    return false;
  }
  m_groups.erase(it);
  save();
  return true;
}
