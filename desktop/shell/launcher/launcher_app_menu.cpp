#include "shell/launcher/launcher_app_menu.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "launcher/app_provider.h"
#include "notification/notifications.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "shell/panel/panel_manager.h"
#include "shell/pinned_apps.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <glib.h>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
  void addToDesktop(std::string path, bool iconsEnabled) {
    std::thread([path = std::move(path), iconsEnabled] {
      auto result = DesktopFolder::addShortcut(path);
      DeferredCall::callLater([result = std::move(result), iconsEnabled] {
        if (!result) {
          const auto reason = result.error() == ENXIO ? i18n::tr("launcher.desktop-unavailable")
                                                      : std::string(g_strerror(result.error()));
          notify::error("Pollen Desktop", i18n::tr("launcher.shortcut-failed"), reason);
        } else if (!iconsEnabled) {
          notify::info("Pollen Desktop", i18n::tr("launcher.shortcut-created"), i18n::tr("launcher.show-icons"));
        }
      });
    }).detach();
  }
} // namespace

LauncherAppMenu::LauncherAppMenu(ConfigService& config, Callbacks callbacks)
    : m_config(config), m_callbacks(std::move(callbacks)) {}

LauncherAppMenu::~LauncherAppMenu() = default;

bool LauncherAppMenu::open(const LauncherResult& base, float scale, float anchorX, float anchorY) {
  const auto& installed = desktopEntries();
  const auto match = std::ranges::find(installed, base.desktopEntryPath, &DesktopEntry::path);
  if (match == installed.end()) {
    return false;
  }

  WaylandConnection* wl = PanelManager::instance().wayland();
  RenderContext* rc = PanelManager::instance().renderContext();
  if (wl == nullptr || rc == nullptr) {
    return false;
  }

  const auto parentCtx = PanelManager::instance().fallbackPopupParentContext();
  if (!parentCtx.has_value()) {
    return false;
  }

  if (m_menu == nullptr) {
    m_menu = std::make_unique<ContextMenuPopup>(*wl, *rc);
  }

  const bool isPinned = shell::pinned_apps::containsEntry(m_config.config().shell.launcher.pinned, *match);

  constexpr std::int32_t kActionOpen = -1;
  constexpr std::int32_t kActionPin = -2;
  constexpr std::int32_t kActionUnpin = -3;
  constexpr std::int32_t kActionAddToDesktop = -4;

  std::vector<ContextMenuControlEntry> entries;
  entries.reserve(match->actions.size() + 3);
  entries.push_back(
      ContextMenuControlEntry{
          .id = kActionOpen,
          .label = i18n::tr("launcher.context-menu.open"),
          .enabled = true,
          .separator = false,
          .hasSubmenu = false,
      }
  );
  // Desktop actions sit above pin/unpin so pin stays last in the menu.
  for (std::int32_t i = 0; i < static_cast<std::int32_t>(match->actions.size()); ++i) {
    entries.push_back(
        ContextMenuControlEntry{
            .id = i,
            .label = match->actions[static_cast<std::size_t>(i)].name,
            .enabled = true,
            .separator = false,
            .hasSubmenu = false,
        }
    );
  }
  entries.push_back(
      ContextMenuControlEntry{
          .id = kActionAddToDesktop,
          .label = i18n::tr("launcher.context-menu.add-to-desktop"),
          .enabled = !match->exec.empty(),
      }
  );
  entries.push_back(
      ContextMenuControlEntry{
          .id = isPinned ? kActionUnpin : kActionPin,
          .label = i18n::tr(isPinned ? "launcher.context-menu.unpin" : "launcher.context-menu.pin"),
          .enabled = true,
          .separator = false,
          .hasSubmenu = false,
      }
  );

  constexpr float kMenuWidth = 240.0F;
  const float minMenuWidth = kMenuWidth * scale;

  PanelManager::instance().beginAttachedPopup(parentCtx->surface);
  PanelManager::instance().setActivePopup(m_menu.get());

  m_menu->setOnDismissed([parentSurface = parentCtx->surface] {
    PanelManager::instance().clearActivePopup();
    PanelManager::instance().endAttachedPopup(parentSurface);
  });

  m_menu->setOnActivate([this, base, app = *match](const ContextMenuControlEntry& entry) {
    if (entry.id == kActionAddToDesktop) {
      addToDesktop(app.path, m_config.config().desktopIcons.enabled);
      return;
    }
    if (entry.id == kActionPin) {
      if (app.id.empty() || shell::pinned_apps::containsEntry(m_config.config().shell.launcher.pinned, app)) {
        return;
      }
      std::vector<std::string> pinned = m_config.config().shell.launcher.pinned;
      pinned.push_back(app.id);
      if (m_config.setOverride({"shell", "launcher", "pinned"}, std::move(pinned))) {
        m_callbacks.pinsChanged();
      }
      return;
    }
    if (entry.id == kActionUnpin) {
      std::vector<std::string> pinned = m_config.config().shell.launcher.pinned;
      shell::pinned_apps::removeEntry(pinned, app);
      if (m_config.setOverride({"shell", "launcher", "pinned"}, std::move(pinned))) {
        m_callbacks.pinsChanged();
      }
      return;
    }
    LauncherResult result = base;
    if (entry.id >= 0 && entry.id < static_cast<std::int32_t>(app.actions.size())) {
      const DesktopAction& action = app.actions[static_cast<std::size_t>(entry.id)];
      result.id = AppProvider::actionResultId(result.desktopEntryPath, action.id);
      result.desktopActionId = action.id;
    } else if (entry.id != kActionOpen) {
      return;
    }

    m_callbacks.activate(result);
  });

  const float inset = std::round(std::max(4.0F, Style::spaceXs * scale));
  const auto ax = static_cast<std::int32_t>(std::round(anchorX - inset));
  const auto ay = static_cast<std::int32_t>(std::round(anchorY - inset));
  const auto aw = static_cast<std::int32_t>(std::round(inset * 2.0F));
  const auto ah = static_cast<std::int32_t>(std::round(inset * 2.0F));

  m_menu->open(
      ContextMenuPopupRequest{
          .entries = std::move(entries),
          .minMenuWidth = minMenuWidth,
          .maxMenuWidth = Style::menuAutoMaxWidth * scale,
          .maxVisible = 12,
          .anchor =
              PopupAnchorRect{
                  .x = ax,
                  .y = ay,
                  .width = std::max(1, aw),
                  .height = std::max(1, ah),
              },
          .parent = PopupSurfaceParent{
              .attach = parentCtx->attach,
              .output = parentCtx->output,
          },
      }
  );
  return true;
}

void LauncherAppMenu::close() {
  if (m_menu != nullptr && m_menu->isOpen()) {
    m_menu->close();
  }
}
