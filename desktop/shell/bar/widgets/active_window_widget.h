#pragma once

#include "icons/app_icon_state.h"
#include "icons/icon_resolver.h"
#include "shell/bar/widget.h"
#include "shell/wayland/wayland_toplevels.h"
#include "ui/signal.h"
#include "ui/style.h"

#include <cstdint>
#include <string>

class Image;
class Label;
class Renderer;
class InputArea;
namespace umbriel {
  class DesktopState;
}

enum class ActiveWindowTitleScrollMode : std::uint8_t {
  None,
  Always,
  OnHover,
};

enum class ActiveWindowDisplayMode : std::uint8_t {
  IconAndText,
  IconOnly,
  TextOnly,
};

class ConfigService;

class ActiveWindowWidget : public Widget {
public:
  struct Options {
    int minWidth = 80;
    int maxWidth = 260;
    int iconSize = static_cast<int>(Style::baseGlyphSize);
    ActiveWindowTitleScrollMode titleScrollMode = ActiveWindowTitleScrollMode::None;
    ActiveWindowDisplayMode displayMode = ActiveWindowDisplayMode::IconAndText;
    bool showEmptyLabel = false;
    std::string emptyLabel;
    bool colorizeIcons = false;
  };

  ActiveWindowWidget(ConfigService& config, umbriel::DesktopState& platform, const Options& options);

  void create() override;

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;
  void applyTitleScrollMode(bool titleVisible);
  void syncWidgetVisibility(bool showWidget);
  void syncState(Renderer& renderer);
  int iconTargetSize() const noexcept;

  ConfigService& m_config;
  umbriel::DesktopState& m_platform;
  float m_maxWidth = 260.0F;
  float m_minWidth = 80.0F;
  float m_iconSize = 16.0F;
  ActiveWindowTitleScrollMode m_titleScrollMode = ActiveWindowTitleScrollMode::None;
  ActiveWindowDisplayMode m_displayMode = ActiveWindowDisplayMode::IconAndText;
  bool m_showEmptyLabel = false;
  std::string m_emptyLabel;
  bool m_colorizeIcons = false;
  InputArea* m_area = nullptr;
  Image* m_icon = nullptr;
  Label* m_title = nullptr;

  IconResolver m_iconResolver;
  ToplevelIcon m_windowIcon;
  AppIconState m_iconState;

  std::string m_lastIdentifier;
  std::string m_lastTitle;
  std::string m_lastAppId;
  std::string m_lastTooltipTitle;
  float m_lastIconRenderScale = 0.0F;
  bool m_lastEmptyState = false;
  bool m_iconColorizeRefreshPending = false;
  Signal<>::ScopedConnection m_appIconColorizeConn;
};
