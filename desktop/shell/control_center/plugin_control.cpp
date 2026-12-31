#include "shell/control_center/plugin_control.h"

#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "scripting/script_api_context.h"
#include "scripting/ui/ui_tree_reconciler.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "umbriel/desktop_state.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <utility>

namespace {
  constexpr Logger kLog("plugin-control");

  std::filesystem::file_time_type mtime(const std::filesystem::path& path) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    return ec ? std::filesystem::file_time_type{} : time;
  }
} // namespace

struct PluginControl::Card {
  std::optional<ui::UiTreeNode> tree;
  ui::UiTreeReconciler reconciler;
  Flex* host = nullptr;
  float scale = 1.0F;
  bool dirty = false;
  bool resetPending = false;
};

PluginControl::PluginControl(scripting::PluginRuntimeContext context, scripting::ControlPresentation presentation)
    : m_context(std::move(context)) {
  if (presentation == scripting::ControlPresentation::Card) {
    m_card = std::make_unique<Card>();
    m_card->reconciler.setCallbackSink([this](const ui::ControlCallback& callback) {
      if (m_runtime && !m_card->resetPending) {
        (void)m_runtime->enqueueCallStrings(
            callback.fn, callback.arg1, callback.arg2, makeScriptSnapshot(), callback.coalesce, callback.coalesceKey,
            callback.session
        );
      }
    });
    m_card->reconciler.setPathResolver([this](const std::string& path) {
      return scripting::resolvePluginPath(m_context.pluginDir, path);
    });
  }
}

PluginControl::~PluginControl() {
  *m_alive = false;
  onPanelClose();
  onClose();
  if (m_runtime) {
    m_runtime->unsubscribe(m_subscription);
    m_runtime->stop();
  }
}

bool PluginControl::matches(
    const scripting::PluginRuntimeContext& context, scripting::ControlPresentation presentation
) const {
  return (m_card != nullptr) == (presentation == scripting::ControlPresentation::Card)
      && m_context.entryId == context.entryId
      && m_context.sourcePath == context.sourcePath
      && m_context.pluginDir == context.pluginDir
      && scripting::settingsEqual(m_context.settings, context.settings);
}

std::unique_ptr<Flex> PluginControl::createCard() {
  if (!m_card) {
    return nullptr;
  }
  m_card->dirty = true;
  return ui::column({.out = &m_card->host, .align = FlexAlign::Stretch, .clipChildren = true, .visible = false});
}

void PluginControl::reconcileCard(Renderer& renderer, float scale) {
  if (!m_card || !m_card->host || (!m_card->dirty && m_card->scale == scale)) {
    return;
  }
  auto& card = *m_card;
  auto& host = *card.host;
  if (card.resetPending) {
    // A new VM must not inherit the old tree's handlers or retained input state.
    card.reconciler.reset();
    if (!host.children().empty()) {
      host.removeChild(host.children().front().get());
    }
    card.resetPending = false;
  }
  if (card.tree) {
    card.reconciler.setScale(scale);
    card.reconciler.reconcile(host, *card.tree, renderer);
  }
  host.setVisible(!host.children().empty());
  card.scale = scale;
  card.dirty = false;
}

void PluginControl::onClose() {
  if (m_card && m_card->host) {
    m_card->reconciler.reset();
    m_card->host = nullptr;
    m_card->resetPending = false;
  }
}

void PluginControl::onPanelOpen() {
  if (m_open) {
    return;
  }
  m_open = true;
  m_scriptWatcher.start(m_context.fileWatcher, m_context.sourcePath, [this, alive = std::weak_ptr(m_alive)] {
    if (auto token = alive.lock(); token && *token && m_open) {
      loadScript(true);
    }
  });
  if ((!m_runtime || m_runtime->unhealthy() || sourceChangedSinceLoad()) && loadScript(false)) {
    return;
  }
  armTimer();
}

void PluginControl::onPanelClose() {
  m_open = false;
  m_updateTimer.stop();
  m_scriptWatcher.stop();
}

bool PluginControl::sourceChangedSinceLoad() const {
  return mtime(m_context.sourcePath) != m_loadedSourceMtime
      || std::ranges::any_of(m_loadedModuleMtimes, [](const auto& module) {
           return mtime(module.first) != module.second;
         });
}

bool PluginControl::loadScript(bool notifyUser) {
  const auto& path = m_context.sourcePath;
  std::ifstream file(path);
  std::ostringstream source;
  source << file.rdbuf();
  if (!source) {
    kLog.warn("control '{}': empty or unreadable source {}", m_context.entryId, path.string());
    if (notifyUser) {
      notify::error("Pollen Desktop", i18n::tr("bar.widgets.scripted.reload-failed"), path.filename().string());
    }
    return false;
  }

  if (!m_runtime) {
    m_runtime = std::make_unique<scripting::ScriptRuntime>(
        m_context.entryId, m_context.settings, m_context.scriptApi, m_context.pluginDir, m_context.httpClient,
        m_context.clipboard
    );
    m_subscription = m_runtime->subscribe([this, alive = std::weak_ptr(m_alive)](scripting::ScriptResult result) {
      if (auto token = alive.lock(); token && *token) {
        handleResult(result);
      }
    });
  }
  resetPresentation(true);
  m_runtime->reload(path.string(), std::move(source).str(), makeScriptSnapshot());
  m_loadedSourceMtime = mtime(path);
  if (notifyUser) {
    kLog.info("hot reload: reloaded control '{}'", m_context.entryId);
    notify::info("Pollen Desktop", i18n::tr("bar.widgets.scripted.reloaded"), path.filename().string());
  }
  return true;
}

void PluginControl::resetPresentation(bool enabled) {
  m_updateTimer.stop();
  m_updateIntervalMs = 1000;
  if (m_card) {
    m_card->tree.reset();
    m_card->dirty = true;
    m_card->resetPending = true;
    if (m_open) {
      PanelManager::instance().requestLayout();
    }
  } else {
    m_label.clear();
    m_iconOn = "circle";
    m_iconOff = "circle";
    m_active.reset();
    m_enabled = enabled;
    if (m_open) {
      PanelManager::instance().refresh();
    }
  }
}

void PluginControl::handleResult(scripting::ScriptResult& result) {
  if (result.modulePathsKnown) {
    m_scriptWatcher.setModulePaths(result.modulePaths);
    m_loadedModuleMtimes.clear();
    for (const auto& path : result.modulePaths) {
      m_loadedModuleMtimes.emplace(path, mtime(path));
    }
  }
  if (result.unhealthy) {
    resetPresentation(false);
    return;
  }

  auto& patch = result.patch;
  const int interval = std::max(16, patch.updateIntervalMs.value_or(m_updateIntervalMs));
  if (result.callbackName == "load" || interval != m_updateIntervalMs) {
    m_updateIntervalMs = interval;
    armTimer();
  }
  if (m_card) {
    if (patch.uiTree && patch.uiTree != m_card->tree) {
      m_card->tree = std::move(patch.uiTree);
      m_card->dirty = true;
      if (m_open) {
        PanelManager::instance().requestLayout();
      }
    }
    return;
  }

  bool changed = false;
  const auto apply = [&changed](auto& field, auto& value) {
    if (value && field != *value) {
      field = std::move(*value); // NOLINT(bugprone-optional-value-conversion): some fields are optional.
      changed = true;
    }
  };
  apply(m_label, patch.label);
  apply(m_iconOn, patch.iconOn);
  apply(m_iconOff, patch.iconOff);
  apply(m_active, patch.active);
  apply(m_enabled, patch.enabled);
  if (changed && m_open) {
    PanelManager::instance().refresh();
  }
}

void PluginControl::armTimer() {
  if (!m_open || !m_runtime || m_runtime->unhealthy() || m_runtime->loadedWithoutUpdate()) {
    return;
  }
  m_updateTimer.startRepeating(std::chrono::milliseconds(m_updateIntervalMs), [this, alive = std::weak_ptr(m_alive)] {
    if (auto token = alive.lock(); token && *token && m_open) {
      (void)m_runtime->enqueueUpdate(makeScriptSnapshot());
    }
  });
}

void PluginControl::onClick() {
  if (m_open && m_enabled) {
    (void)m_runtime->enqueueCall("onClick", makeScriptSnapshot());
  }
}

std::function<void()> PluginControl::rightClickAction() {
  return [this] {
    if (m_open && m_enabled) {
      (void)m_runtime->enqueueCall("onRightClick", makeScriptSnapshot());
    }
  };
}

scripting::ScriptSnapshot PluginControl::makeScriptSnapshot() const {
  scripting::ScriptSnapshot snapshot;
  if (auto* platform = m_context.platform) {
    const auto* info = platform->preferredInteractiveOutputInfo();
    if (info) {
      snapshot.focusedOutputName = info->connectorName;
    }
  }
  m_context.scriptApi.setFocusedOutputName(snapshot.focusedOutputName);
  return snapshot;
}
