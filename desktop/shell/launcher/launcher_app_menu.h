#pragma once

#include <functional>
#include <memory>

class ConfigService;
class ContextMenuPopup;
struct LauncherResult;

// The context menu of an application result: open it, run one of its desktop actions, pin or unpin it.
class LauncherAppMenu {
public:
  struct Callbacks {
    // The result carries the chosen desktop action, if any.
    std::function<void(const LauncherResult& result)> activate;
    std::function<void()> pinsChanged;
  };

  LauncherAppMenu(ConfigService& config, Callbacks callbacks);
  ~LauncherAppMenu();

  // Returns false when the result is not an installed application or there is no surface to attach to.
  [[nodiscard]] bool open(const LauncherResult& base, float scale, float anchorX, float anchorY);
  void close();

private:
  ConfigService& m_config;
  Callbacks m_callbacks;
  std::unique_ptr<ContextMenuPopup> m_menu;
};
