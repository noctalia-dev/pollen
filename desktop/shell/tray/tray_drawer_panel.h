#pragma once

#include "shell/panel/panel.h"
#include "shell/tray/tray_settings.h"

#include <memory>
#include <string>
#include <vector>

class ConfigService;
class TrayService;

class TrayDrawerPanel : public Panel {
public:
  TrayDrawerPanel(TrayService* tray, ConfigService* config);
  ~TrayDrawerPanel() override;

  void prepareForBar(const BarConfig* bar, wl_output* output) override;
  void create() override;
  void onClose() override;
  bool isContextActive(std::string_view context) const override;

  float preferredWidth() const override;
  float preferredHeight() const override;
  PanelPlacement panelPlacement() const noexcept override;
  std::optional<float> detachedBackgroundOpacityOverride() const noexcept override;
  LayerShellKeyboard keyboardMode() const override { return LayerShellKeyboard::OnDemand; }
  void setAnimationManager(AnimationManager* mgr) noexcept override;

private:
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  float resolvedItemGap() const;
  std::size_t visibleItemCount() const;
  std::string_view widgetName() const noexcept;

  TrayService* m_tray = nullptr;
  ConfigService* m_config = nullptr;
  IpcInvocationContext m_source;
  tray::ResolvedTrayOptions m_resolved;
  std::unique_ptr<TrayWidget> m_drawerWidget;
};
