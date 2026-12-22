#include "shell/bar/widgets/dock/model.h"

#include "icons/app_identity.h"
#include "util/string_utils.h"

#include <algorithm>
#include <format>
#include <tuple>
#include <unordered_set>

namespace shell::dock {
  namespace {

    std::string workspaceGroupLabel(
        const Workspace& workspace, std::size_t index, pollen::desktop::ipc::dock::WorkspaceLabel source
    ) {
      using pollen::desktop::ipc::dock::WorkspaceLabel;
      if (source == WorkspaceLabel::None) {
        return {};
      }
      if (source == WorkspaceLabel::Name && !workspace.name.empty()) {
        return workspace.name;
      }
      if (source == WorkspaceLabel::Id && workspace.index) {
        return std::to_string(*workspace.index);
      }
      if (!workspace.id.empty()) {
        return workspace.id;
      }
      return std::to_string(workspace.coordinates.empty() ? index + 1 : workspace.coordinates.front() + 1U);
    }

    void collectWindows(
        DockModel& next, std::vector<OutputSnapshot>& outputs, const DockWidgetOptions& options,
        std::unordered_set<std::string_view>& seen
    ) {
      std::size_t capacity = 0;
      for (const auto& snapshot : outputs) {
        capacity += snapshot.windows.size();
      }
      // Keep window IDs stable for the lifetime of the non-owning duplicate filter.
      next.windows.reserve(capacity);
      next.windowOutputs.reserve(capacity);
      for (std::size_t ordinal = 0; ordinal < outputs.size(); ++ordinal) {
        auto& snapshot = outputs[ordinal];
        auto& workspaces = snapshot.workspaces;
        std::unordered_map<std::string_view, std::size_t> byId;
        for (std::size_t i = 0; i < workspaces.size(); ++i) {
          byId.emplace(workspaces[i].id, i);
        }
        // During an ext-workspace transition, only the unfiltered strip can show unattached windows.
        const bool includeUnknown =
            !options.grouped() && !options.onlyActiveWorkspace && options.hiddenWorkspaces.empty();
        std::vector<std::vector<WorkspaceWindowAssignment*>> buckets(workspaces.size() + includeUnknown);
        for (auto& window : snapshot.windows) {
          if (window.windowId.empty()) {
            continue;
          }
          if (const auto it = byId.find(window.workspaceKey); it != byId.end()) {
            buckets[it->second].push_back(&window);
          } else if (includeUnknown) {
            buckets.back().push_back(&window);
          }
        }
        for (std::size_t i = 0; i < buckets.size(); ++i) {
          if (i < workspaces.size() && !includesWorkspace(workspaces[i], options)) {
            continue;
          }
          std::ranges::sort(buckets[i], {}, [](const auto* w) { return std::tie(w->x, w->y, w->windowId); });
          const auto first = next.windows.size();
          for (auto* window : buckets[i]) {
            next.windows.push_back(std::move(*window));
            if (!seen.insert(next.windows.back().windowId).second) {
              next.windows.pop_back();
            } else {
              next.windowOutputs.push_back(snapshot.output);
            }
          }
          if (options.grouped()) {
            auto& workspace = workspaces[i];
            auto label = workspaceGroupLabel(workspace, i, options.workspaceLabel);
            if (!label.empty() && options.showAllOutputs && outputs.size() > 1) {
              label += "\u00B7" + std::to_string(ordinal + 1);
            }
            const auto count = next.windows.size() - first;
            const bool visible = count || workspace.active || !options.hideEmptyWorkspaces;
            next.groups.push_back(
                {.workspace = std::move(workspace),
                 .output = snapshot.output,
                 .label = std::move(label),
                 .count = count,
                 .visible = visible}
            );
          }
        }
      }
    }

    bool sameContent(const DockModel& old, const DockModel& next) {
      if (old.focused != next.focused
          || !std::ranges::equal(
              old.groups, next.groups,
              [](const Group& a, const Group& b) {
                return a.workspace.active == b.workspace.active
                    && a.workspace.occupied == b.workspace.occupied
                    && a.workspace.urgent == b.workspace.urgent
                    && a.label == b.label
                    && a.workspace.name == b.workspace.name;
              }
          )
          || old.windowOutputs != next.windowOutputs
          || !std::ranges::equal(old.windows, next.windows, [](const auto& a, const auto& b) {
               return a.workspaceKey == b.workspaceKey && a.title == b.title && a.minimizeState == b.minimizeState;
             })) {
        return false;
      }
      return std::ranges::equal(old.tiles, next.tiles, [](const Tile& a, const Tile& b) {
        return !a.entry
            || (a.entry->name == b.entry->name
                && std::ranges::equal(a.entry->actions, b.entry->actions, [](const auto& left, const auto& right) {
                     return left.id == right.id && left.name == right.name && left.exec == right.exec;
                   }));
      });
    }

    bool sameStructure(const DockModel& old, const DockModel& next) {
      if (!std::ranges::equal(old.groups, next.groups, [](const Group& a, const Group& b) {
            return a.output == b.output && a.workspace.id == b.workspace.id && a.visible == b.visible;
          })) {
        return false;
      }
      return std::ranges::equal(old.tiles, next.tiles, [&](const Tile& a, const Tile& b) {
        if (a.key != b.key
            || a.appId != b.appId
            || a.entry.has_value() != b.entry.has_value()
            || (a.entry && (a.entry->id != b.entry->id || a.entry->icon != b.entry->icon))) {
          return false;
        }
        return std::ranges::equal(a.members, b.members, [&](std::size_t left, std::size_t right) {
          const auto& before = old.windows[left];
          const auto& after = next.windows[right];
          return before.windowId == after.windowId
              && (a.members.size() != 1
                  || (before.iconPixels == after.iconPixels && before.iconName == after.iconName));
        });
      });
    }

  } // namespace

  bool includesWorkspace(const Workspace& workspace, const DockWidgetOptions& options) {
    return workspace.active
        || (!options.onlyActiveWorkspace
            && (workspace.name.empty() || !std::ranges::contains(options.hiddenWorkspaces, workspace.name)));
  }

  std::vector<std::string> normalizedPins(std::span<const std::string> pinned) {
    std::vector<std::string> result;
    std::unordered_set<std::string_view> seen;
    for (const auto& id : pinned) {
      if (!id.empty() && seen.insert(id).second) {
        result.push_back(id);
      }
    }
    return result;
  }

  void DockModel::project(
      std::vector<OutputSnapshot> outputs, std::optional<std::string> focus, std::span<const DesktopEntry> entries,
      const DockWidgetOptions& options
  ) {
    DockModel next;
    std::unordered_set<std::string_view> seen;
    collectWindows(next, outputs, options, seen);
    next.focused = std::move(focus);
    next.m_focusOrder = std::move(m_focusOrder);
    next.m_focusSerial = m_focusSerial;
    std::erase_if(next.m_focusOrder, [&](const auto& item) { return !seen.contains(item.first); });
    if (next.focused && seen.contains(*next.focused)) {
      next.m_focusOrder[*next.focused] = ++next.m_focusSerial;
    }

    auto pins = normalizedPins(options.pinned);
    next.favorites = pins.size();
    next.tiles.reserve(pins.size() + (options.showRunning ? next.windows.size() : 0));
    std::unordered_map<std::string_view, std::size_t> favoritesById;
    for (auto& id : pins) {
      auto& tile = next.tiles.emplace_back();
      tile.key = "favorite:" + id;
      tile.favorite = true;
      tile.appId = std::move(id);
      favoritesById.emplace(tile.appId, next.tiles.size() - 1);
      const auto entry = std::ranges::find(entries, tile.appId, &DesktopEntry::id);
      if (entry != entries.end() && !entry->hidden && !entry->noDisplay) {
        tile.entry = *entry;
      }
    }

    std::unordered_map<std::string_view, std::size_t> previous;
    if (options.combineByApp && options.showRunning) {
      for (std::size_t i = favorites; i < tiles.size(); ++i) {
        previous.emplace(tiles[i].key, i);
      }
    }
    struct App {
      std::optional<DesktopEntry> entry;
      std::string key;
    };
    std::unordered_map<std::string_view, App> apps;
    std::size_t cursor = 0;
    auto appendRun = [&](std::size_t count, const std::string& prefix) {
      const auto first = next.tiles.size();
      std::unordered_map<std::string_view, std::size_t> combined;
      const auto end = cursor + count;
      for (; cursor < end; ++cursor) {
        const auto& window = next.windows[cursor];
        auto [it, inserted] = apps.try_emplace(window.appId);
        auto& app = it->second;
        if (inserted && !window.appId.empty()) {
          app.entry = app_identity::findDesktopEntryExact(window.appId, entries);
          app.key = app.entry ? "desktop:" + app.entry->id : "app:" + StringUtils::toLower(window.appId);
        }
        const auto& id = app.entry ? app.entry->id : window.appId;
        const auto pin = favoritesById.find(id);
        if (pin != favoritesById.end()) {
          next.tiles[pin->second].members.push_back(cursor);
        }
        if (!options.showRunning || (pin != favoritesById.end() && options.combineByApp && !options.grouped())) {
          continue;
        }
        const bool combine = options.combineByApp && !app.key.empty();
        if (combine) {
          auto [pos, added] = combined.try_emplace(app.key, next.tiles.size());
          if (!added) {
            next.tiles[pos->second].members.push_back(cursor);
            continue;
          }
        }
        auto& tile = next.tiles.emplace_back();
        tile.key = prefix + (combine ? app.key : "window:" + window.windowId);
        tile.appId = id;
        tile.entry = app.entry;
        tile.members.push_back(cursor);
      }
      if (!previous.empty()) {
        const auto rank = [&](const Tile& tile) {
          const auto it = previous.find(tile.key);
          return it != previous.end() ? it->second : tiles.size();
        };
        auto run = std::span(next.tiles).subspan(first);
        if (!std::ranges::is_sorted(run, {}, rank)) {
          std::ranges::stable_sort(run, {}, rank);
        }
      }
    };
    if (options.grouped()) {
      for (auto& group : next.groups) {
        group.first = next.tiles.size();
        if (group.count) {
          const auto& id = group.workspace.id;
          appendRun(group.count, std::format("group:{}:{}:{}:", static_cast<void*>(group.output), id.size(), id));
        }
        group.end = next.tiles.size();
      }
    } else {
      appendRun(next.windows.size(), {});
    }

    for (auto& tile : next.tiles) {
      std::uint64_t latest = 0;
      tile.allMinimized = !tile.members.empty();
      for (std::size_t i = 0; i < tile.members.size(); ++i) {
        const auto& window = next.windows[tile.members[i]];
        tile.allMinimized &= window.minimizeState && window.minimizeState->minimized;
        tile.active |= window.windowId == next.focused;
        const auto it = next.m_focusOrder.find(window.windowId);
        if (it != next.m_focusOrder.end() && it->second > latest) {
          latest = it->second;
          tile.selected = i;
        }
      }
    }
    next.generation = generation + !sameStructure(*this, next);
    next.revision = revision + (next.generation != generation || !sameContent(*this, next));
    *this = std::move(next);
  }

  const WorkspaceWindowAssignment* DockModel::target(const Tile& tile, bool cycle) const {
    if (tile.members.empty()) {
      return nullptr;
    }
    const auto index =
        cycle && tile.active && tile.members.size() > 1 ? (tile.selected + 1) % tile.members.size() : tile.selected;
    return &windows[tile.members[index]];
  }

  const std::string& DockModel::title(const Tile& tile) const {
    if (const auto* window = target(tile, false); window && !window->title.empty()) {
      return window->title;
    }
    return tile.entry && !tile.entry->name.empty() ? tile.entry->name : tile.appId;
  }

  std::optional<std::size_t>
  DockModel::adjacent(int direction, const DockWidgetOptions& options, wl_output* host) const {
    if (!direction) {
      return std::nullopt;
    }
    if (options.grouped()) {
      auto current =
          std::ranges::find_if(groups, [&](const Group& g) { return g.output == host && g.workspace.active; });
      if (current == groups.end()) {
        current = std::ranges::find_if(groups, [](const Group& g) { return g.workspace.active; });
      }
      if (current == groups.end() && direction > 0) {
        return groups.empty() ? std::nullopt : std::optional<std::size_t>(0);
      }
      const auto index = current - groups.begin() + (direction > 0 ? 1 : -1);
      if (index >= 0 && index < std::ssize(groups)) {
        return index;
      }
      return std::nullopt;
    }
    const auto first = options.showRunning && !options.combineByApp ? favorites : 0;
    const auto run = std::span(tiles).subspan(first);
    const auto active = std::ranges::find(run, true, &Tile::active);
    if (active != run.end()) {
      const int step = direction > 0 ? 1 : -1;
      for (auto i = active - run.begin() + step; i >= 0 && i < std::ssize(run); i += step) {
        const auto index = static_cast<std::size_t>(i);
        if (!run[index].members.empty()) {
          return first + index;
        }
      }
    }
    return std::nullopt;
  }

} // namespace shell::dock
