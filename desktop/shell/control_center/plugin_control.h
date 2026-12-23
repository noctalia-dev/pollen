#pragma once

#include "core/timer_manager.h"
#include "scripting/plugin_manifest.h"
#include "scripting/plugin_runtime_context.h"
#include "scripting/plugin_script_watcher.h"
#include "scripting/script_runtime.h"
#include "shell/control_center/control_registry.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

class Flex;
class Renderer;

// The runtime and last presentation survive Home rebuilds. Only the mounted
// scene owns nodes, and only an open Home polls the script or watches files.
class PluginControl final : public ControlTile {
public:
  PluginControl(scripting::PluginRuntimeContext context, scripting::ControlPresentation presentation);
  ~PluginControl() override;

  bool matches(const scripting::PluginRuntimeContext& context, scripting::ControlPresentation presentation) const;
  void onPanelOpen();
  void onPanelClose();
  void onClose();

  std::unique_ptr<Flex> createCard();
  void reconcileCard(Renderer& renderer, float scale);

  std::string defaultLabel() const override { return m_label.empty() ? m_context.entryId : m_label; }
  std::string_view iconOn() const override { return m_iconOn; }
  std::string_view iconOff() const override { return m_iconOff; }
  bool isToggle() const override { return m_active.has_value(); }
  bool enabled() const override { return m_enabled; }
  bool active() const override { return m_active.value_or(false); }
  void onClick() override;
  std::function<void()> rightClickAction() override;

private:
  struct Card;
  bool loadScript(bool notifyUser);
  bool sourceChangedSinceLoad() const;
  void resetPresentation(bool enabled);
  void handleResult(scripting::ScriptResult& result);
  void armTimer();
  scripting::ScriptSnapshot makeScriptSnapshot() const;

  scripting::PluginRuntimeContext m_context;
  std::unique_ptr<Card> m_card;
  std::unique_ptr<scripting::ScriptRuntime> m_runtime;
  scripting::ScriptRuntime::SubscriberId m_subscription = 0;
  scripting::PluginScriptWatcher m_scriptWatcher;
  std::string m_label;
  std::string m_iconOn = "circle";
  std::string m_iconOff = "circle";
  std::optional<bool> m_active;
  bool m_enabled = false;
  bool m_open = false;
  Timer m_updateTimer;
  int m_updateIntervalMs = 1000;
  std::filesystem::file_time_type m_loadedSourceMtime{};
  std::unordered_map<std::filesystem::path, std::filesystem::file_time_type> m_loadedModuleMtimes;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};
