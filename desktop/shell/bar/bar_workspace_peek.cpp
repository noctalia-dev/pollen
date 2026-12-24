#include "shell/bar/bar_workspace_peek.h"

#include "shell/bar/bar_instance.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace {
  constexpr std::chrono::milliseconds kWorkspaceRevealDebounce{80};
  constexpr std::chrono::milliseconds kWorkspacePeekHold{450};

  std::string activeWorkspaceId(const std::vector<Workspace>& workspaces) {
    for (const auto& workspace : workspaces) {
      if (workspace.active) {
        if (!workspace.id.empty()) {
          return workspace.id;
        }
        return workspace.name;
      }
    }
    return {};
  }
} // namespace

BarWorkspacePeek::BarWorkspacePeek(
    const umbriel::DesktopState& platform, const WaylandConnection& wayland,
    const std::vector<std::unique_ptr<BarInstance>>& instances
)
    : m_platform(platform), m_wayland(wayland), m_instances(instances) {}

void BarWorkspacePeek::onWorkspaceChanged() {
  bool anyChanged = false;
  for (const auto& output : m_wayland.outputs()) {
    const std::string activeId = activeWorkspaceId(m_platform.workspaces(output.output));
    if (activeId.empty()) {
      continue;
    }

    auto& last = m_lastActiveByOutput[output.name];
    if (!last.empty() && last != activeId) {
      m_pendingOutputs.insert(output.name);
      anyChanged = true;
    }
    last = activeId;
  }

  if (anyChanged) {
    m_revealDebounce.start(kWorkspaceRevealDebounce, [this] { revealPending(); });
  }
}

void BarWorkspacePeek::onOutputChange() {
  const auto& outputs = m_wayland.outputs();
  std::erase_if(m_lastActiveByOutput, [&outputs](const auto& pair) {
    return std::ranges::find(outputs, pair.first, &WaylandOutput::name) == outputs.end();
  });

  for (const auto& output : outputs) {
    if (!output.done || !output.hasUsableGeometry()) {
      continue;
    }
    auto& last = m_lastActiveByOutput[output.name];
    if (last.empty()) {
      last = activeWorkspaceId(m_platform.workspaces(output.output));
    }
  }
}

bool BarWorkspacePeek::active() const noexcept { return m_revealDebounce.active() || m_hideTimer.active(); }

void BarWorkspacePeek::revealPending() {
  const auto pendingOutputs = std::move(m_pendingOutputs);
  m_pendingOutputs.clear();

  std::vector<BarInstance*> peeked;
  peeked.reserve(m_instances.size());
  for (const std::uint32_t outputName : pendingOutputs) {
    for (const auto& instanceUp : m_instances) {
      auto* instance = instanceUp.get();
      if (instance->outputName != outputName
          || !instance->barConfig.enabled
          || !instance->barConfig.isAutoHideEnabled()
          || !instance->barConfig.showOnWorkspaceSwitch) {
        continue;
      }

      instance->reveal();
      if (instance->pointer.inside) {
        continue;
      }
      if (!instance->autoHideSuppressed()) {
        peeked.push_back(instance);
      }
    }
  }

  if (peeked.empty()) {
    return;
  }

  m_hideTimer.start(kWorkspacePeekHold, [this, peeked = std::move(peeked)] {
    for (BarInstance* instance : peeked) {
      // Instances may have been destroyed (output removal, reload) while the timer was pending.
      const bool alive = std::ranges::any_of(m_instances, [instance](const std::unique_ptr<BarInstance>& up) {
        return up.get() == instance;
      });
      if (alive && instance->pointerHideAllowed() && !instance->pointer.inside && !instance->autoHideSuppressed()) {
        instance->hide(true);
      }
    }
  });
}
