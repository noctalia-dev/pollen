#include "shell/bar/widgets/workspaces/model.h"

#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <utility>

namespace {
  bool isEmptyWorkspace(const Workspace& workspace) {
    return !workspace.occupied && !workspace.active && !workspace.urgent;
  }

  // Numeric workspace IDs ("10", "11") must not be truncated like word labels.
  bool isNumericLabel(std::string_view label) {
    return !label.empty()
        && std::ranges::all_of(label, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
  }

  std::optional<std::size_t> numericWorkspaceId(const Workspace& workspace) {
    const auto parseLeadingNumber = [](const std::string& value) -> std::optional<std::size_t> {
      if (value.empty() || !std::isdigit(static_cast<unsigned char>(value.front()))) {
        return std::nullopt;
      }

      std::size_t parsed = 0;
      std::size_t index = 0;
      while (index < value.size() && std::isdigit(static_cast<unsigned char>(value[index]))) {
        parsed = (parsed * 10) + static_cast<std::size_t>(value[index] - '0');
        ++index;
      }
      return parsed > 0 ? std::optional<std::size_t>(parsed) : std::nullopt;
    };

    if (const auto id = parseLeadingNumber(workspace.id); id.has_value()) {
      return id;
    }
    return parseLeadingNumber(workspace.name);
  }
} // namespace

namespace shell::workspaces {
  std::string identityKey(const State& state) {
    const auto& workspace = state.workspace;
    const std::string outputKey = std::to_string(reinterpret_cast<std::uintptr_t>(state.output)) + ":";
    if (!workspace.id.empty()) {
      return outputKey + "id:" + workspace.id;
    }
    if (!workspace.name.empty()) {
      return outputKey + "name:" + workspace.name;
    }
    if (!workspace.coordinates.empty()) {
      std::string key = "coords:";
      for (const auto coord : workspace.coordinates) {
        key += "/" + std::to_string(coord);
      }
      return outputKey + key;
    }
    return {};
  }

  bool isHidden(const Workspace& workspace, const WorkspacesWidgetOptions& options) {
    return options.hideWhenEmpty && isEmptyWorkspace(workspace);
  }

  std::string label(const Workspace& workspace, std::size_t displayIndex, const WorkspacesWidgetOptions& options) {
    std::string label;
    if (options.labelSource == WorkspacesLabelSource::Id) {
      if (const auto numericId = numericWorkspaceId(workspace); numericId.has_value()) {
        label = std::to_string(*numericId);
      } else if (!workspace.name.empty()) {
        // Named workspaces have no numeric id, so the name beats labeling them by bar position.
        label = workspace.name;
      } else {
        label = std::to_string(displayIndex + 1);
      }
    } else {
      label = !workspace.name.empty() ? workspace.name : workspace.id;
    }

    // Only truncate non-numeric labels (words like "VESKTOP" → "VE").
    // Numeric labels (workspace IDs like "10", "11") stay as-is.
    if (!isNumericLabel(label) && options.maxLabelChars > 0) {
      label = StringUtils::truncateUtf8CodePoints(label, options.maxLabelChars);
    }

    return label;
  }

  // Precedence: the master switch wins everywhere, then the style's own annotation
  // rule, then label content, then the occupied filter. FocusHint annotates only the
  // focused workspace, so the occupied filter never applies to it.
  // An empty label still annotates when the focused app icon fills the pill.
  bool showsLabel(
      const Workspace& workspace, std::string_view label, bool hasFocusedApp, const WorkspacesWidgetOptions& options
  ) {
    if (!options.showLabels || isHidden(workspace, options)) {
      return false;
    }
    if (options.style == WorkspacesStyle::FocusHint) {
      return workspace.active && (!label.empty() || hasFocusedApp);
    }
    if (label.empty()) {
      return false;
    }
    return !options.labelsOnlyWhenOccupied || workspace.occupied || workspace.active;
  }

  std::string tooltip(const Workspace& workspace, std::string_view label, bool showLabel) {
    if (workspace.name.empty() || (showLabel && label == workspace.name)) {
      return {};
    }
    return workspace.name;
  }

  Change compare(std::span<const State> before, std::span<const State> after, const WorkspacesWidgetOptions& options) {
    if (after.size() != before.size()) {
      return Change::Structure;
    }
    Change change = Change::None;
    for (std::size_t i = 0; i < after.size(); ++i) {
      const auto& a = after[i].workspace;
      const auto& b = before[i].workspace;
      if (after[i].output != before[i].output || a.id != b.id || a.name != b.name || a.coordinates != b.coordinates) {
        return Change::Structure;
      }
      if (isHidden(a, options) != isHidden(b, options)) {
        change = Change::Visibility;
      } else if (a.active != b.active || a.urgent != b.urgent || a.occupied != b.occupied) {
        change = std::max(change, Change::State);
      }
    }
    return change;
  }

  std::vector<Entry> mergeEntries(
      std::span<const State> current, std::span<const Snapshot> snapshots, bool hasFocusedApp,
      const WorkspacesWidgetOptions& options
  ) {
    std::vector<Entry> entries;
    entries.reserve(current.size() + snapshots.size());

    std::size_t cursor = 0;
    const auto appendExitingBefore = [&](std::size_t limit) {
      while (cursor < limit) {
        const auto& snapshot = snapshots[cursor++];
        if (std::ranges::contains(current, snapshot.key, identityKey)) {
          continue;
        }
        entries.push_back({
            .workspace = snapshot.workspace,
            .output = snapshot.output,
            .key = snapshot.key,
            .label = snapshot.label,
            .showLabel = snapshot.showLabel,
            .exiting = true,
            .snapshot = &snapshot,
        });
      }
    };

    for (std::size_t i = 0; i < current.size(); ++i) {
      const auto& [workspace, output] = current[i];
      std::string key = identityKey(current[i]);
      const auto found = std::ranges::find(snapshots, key, &Snapshot::key);
      const bool known = found != snapshots.end();
      const auto index = static_cast<std::size_t>(found - snapshots.begin());
      if (known) {
        appendExitingBefore(index);
      }

      std::string text = label(workspace, i, options);
      const bool showLabel = showsLabel(workspace, text, hasFocusedApp, options);
      entries.push_back({
          .workspace = workspace,
          .output = output,
          .key = std::move(key),
          .label = std::move(text),
          .showLabel = showLabel,
          .snapshot = known ? &*found : nullptr,
      });

      if (known && cursor == index) {
        ++cursor;
      }
    }
    appendExitingBefore(snapshots.size());
    return entries;
  }
} // namespace shell::workspaces
