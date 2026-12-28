#include "app/workspace_application.h"

#include "app/file_manager_service.h"
#include "app/startup_trace.h"
#include "browser/tab_workspace.h"
#include "clipboard/text_clipboard.h"
#include "config/settings.h"
#include "config/state_store.h"
#include "config/view_preference_writer.h"
#include "core/deferred_call.h"
#include "icons/icon_resolver.h"
#include "platform/desktop_integration.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <csignal>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

volatile std::sig_atomic_t g_stopRequested = 0;

namespace {
  constexpr const char* kNoTabForWindow = "Close a tab before opening another window.";
  constexpr const char* kNoPageForWindow = "Too many Luciole pages are open.";
} // namespace

WorkspaceApplication::WorkspaceApplication(
    WaylandConnection& connection, RenderContext& renderer, TextInputService& input,
    luciole::WaylandTextClipboard& clipboard, luciole::BrowserSettings settings, luciole::StartupMode mode
)
    : m_connection(connection), m_renderer(renderer), m_input(input), m_clipboard(clipboard),
      m_defaults(std::move(settings)), m_palette(m_defaults.colorScheme),
      m_preferences(luciole::ConfigPaths::fromEnvironment()), m_pins(luciole::StateStore::pathFromEnvironment()),
      m_folderViews(luciole::FolderViewStore::pathFromEnvironment(), m_defaults.rememberFolderViews) {
  m_model.setTabsPerPane(m_defaults.tabsPerPane);
  m_preferences.setChangedCallback([this, mode](const std::string& error) {
    if (m_preferences.settings()) {
      m_defaults = m_preferences.settings()->browser;
      m_model.setTabsPerPane(m_defaults.tabsPerPane);
      if (mode != luciole::StartupMode::FileChooserService) {
        m_session.setEnabled(m_defaults.restoreLastWindow, browsingWindow());
      }
      luciole::setActiveKeybinds(m_defaults.keybinds);
      for (auto& [id, window] : m_windows) {
        (void)id;
        window->settingsChanged();
      }
      // Live Style bindings update open widgets; controls built afterwards pick the values up directly.
      Style::setCornerRadiusScale(static_cast<float>(m_defaults.cornerRadiusScale));
      Style::setCloseButtonsEnabled(m_defaults.showCloseButtons);
      MotionService::instance().setEnabled(!m_defaults.reduceAnimations);
      m_palette.setScheme(m_defaults.colorScheme);
      m_folderViews.setEnabled(m_defaults.rememberFolderViews);
    }
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->preferencesChanged(error);
    }
    // Unchanged windows ignore the request; changed ones rebuild their strips when the compositor answers.
    for (auto& [id, window] : m_windows) {
      (void)id;
      window->surface().setPreferCSD(!m_defaults.useSSD);
      window->syncTitle();
    }
  });
  m_clipboard.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->clipboardChanged();
    }
  });
  m_clipboard.setDropCallbacks(
      [this](wl_surface* surface, float x, float y) {
        clearExternalDrops();
        const std::vector<luciole::Bookmark>* pins = nullptr;
        for (const auto& [id, page] : m_pages) {
          (void)id;
          if (const auto* folders = page->draggedFolders()) {
            pins = folders;
          }
        }
        for (const auto& [id, window] : m_windows) {
          (void)id;
          if (!window->closed() && window->surface().wlSurface() == surface) {
            return window->externalDrop(x, y, pins);
          }
        }
        return luciole::FileDropTarget{};
      },
      [this] { clearExternalDrops(); }
  );
  m_preferences.startWatching();
  m_folderViews.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->folderViewsChanged();
    }
  });
  m_pins.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->placesChanged();
    }
  });
  m_drives.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->drivesChanged();
    }
  });
  // Undo history would keep the drive busy for the program ejecting it.
  m_drives.setUnmountingCallback([this](const luciole::Location& root) {
    m_hub.prepareDriveRemoval(root, [](const auto&) {});
  });
  m_drives.setUsageChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->driveUsageChanged();
    }
  });
  m_icons.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->iconsReady();
    }
  });
  updateIconColorScheme();
  m_paletteConnection = paletteChanged().connect([this] {
    if (updateIconColorScheme()) {
      iconsChanged();
    }
  });
  m_thumbnails.setOptions(m_defaults.thumbnails);
  m_thumbnails.setChangedCallback([this] {
    for (auto& [id, page] : m_pages) {
      (void)id;
      page->thumbnailsChanged();
    }
  });
  m_pins.reload();
  if (mode != luciole::StartupMode::FileChooserService) {
    m_model.setSessionChangedCallback([this](auto window) { sessionChanged(window); });
    m_session.start(m_defaults.restoreLastWindow);
  }
}

SharedTextureCache& WorkspaceApplication::imageTextures() { return m_icons.textures(); }

WorkspaceApplication::~WorkspaceApplication() {
  m_lifetime.reset();
  m_clipboard.setChangedCallback({});
  m_clipboard.setDropCallbacks({}, {});
  m_preferences.setChangedCallback({});
  m_pins.setChangedCallback({});
  m_drives.setChangedCallback({});
  m_drives.setUnmountingCallback({});
  m_drives.setUsageChangedCallback({});
  m_icons.setChangedCallback({});
  m_thumbnails.setChangedCallback({});
  for (auto& [id, window] : m_windows) {
    (void)id;
    window->destroyScene();
  }
  m_pages.clear();
}

void WorkspaceApplication::open(const luciole::InstanceRequest& request) {
  const auto existing = m_defaults.singleWindow ? browsingWindow() : luciole::WindowId{0};
  if (existing && request.locations.empty()) {
    // A bare launch only raises the window.
    selectTab(existing, m_model.windows().at(existing).active);
    m_connection.extension<luciole::DesktopIntegration>().activate(
        request.activationToken, m_windows.at(existing)->surface().wlSurface()
    );
    return;
  }
  const auto window = existing ? existing : newWindow();
  if (!window) {
    throw std::runtime_error(freePages() == 0 ? kNoPageForWindow : kNoTabForWindow);
  }
  auto& target = *m_windows.at(window);
  luciole::TabId first = 0;
  const SessionSaver::Hold hold(m_session);
  if (request.locations.empty()) {
    if (restoreLastWindow(window)) {
      first = m_model.windows().at(window).active;
    } else {
      first = newTab(window, std::nullopt);
    }
  }
  for (const auto& location : request.locations) {
    const auto tab = newTab(window, location, PageSource::Launch);
    if (!tab) {
      break;
    }
    first = first ? first : tab;
  }
  if (!first) {
    if (!existing) {
      target.surface().close();
      throw std::runtime_error(kNoTabForWindow);
    }
    throw std::runtime_error("Close a tab before opening another.");
  }
  selectTab(window, first);
  if (existing) {
    m_connection.extension<luciole::DesktopIntegration>().activate(
        request.activationToken, target.surface().wlSurface()
    );
  } else {
    // The initial empty commit configures the toplevel. Wait for its first buffer before requesting focus.
    target.activateWhenPresented(request.activationToken);
  }
}

void WorkspaceApplication::show(const luciole::FileManagerRequest& request) {
  std::vector<std::pair<luciole::Location, std::vector<luciole::Location>>> groups;
  for (const auto& location : request.locations) {
    auto parent = request.kind == luciole::FileManagerRequest::Kind::Folders ? std::nullopt : location.parent();
    if (!parent) {
      groups.emplace_back(location, std::vector<luciole::Location>{});
      continue;
    }
    auto folder = std::move(*parent);
    const auto found = std::ranges::find(groups, folder, [](const auto& group) { return group.first; });
    if (found != groups.end() && !found->second.empty()) {
      found->second.push_back(location);
    } else {
      groups.emplace_back(std::move(folder), std::vector{location});
    }
  }
  const auto existing = m_defaults.singleWindow ? browsingWindow() : luciole::WindowId{0};
  const auto window = existing ? existing : newWindow();
  if (!window) {
    throw std::runtime_error(freePages() == 0 ? kNoPageForWindow : kNoTabForWindow);
  }
  const SessionSaver::Hold hold(m_session);
  luciole::TabId first = 0;
  for (auto& [folder, items] : groups) {
    const auto tab = newTab(window, folder, items.empty() ? PageSource::Launch : PageSource::Folder);
    if (!tab) {
      break;
    }
    first = first ? first : tab;
    if (!items.empty()) {
      m_pages.at(tab)->reveals().show(
          std::move(items), request.kind == luciole::FileManagerRequest::Kind::ItemProperties
      );
    }
  }
  if (first) {
    selectTab(window, first);
    if (existing) {
      m_connection.activateSurface(m_windows.at(window)->surface().wlSurface());
    }
  }
}

void WorkspaceApplication::choose(
    luciole::FileChooserRequest request, const std::shared_ptr<luciole::FileChooserCall>& call
) {
  auto folder = request.currentFolder;
  // The application's suggestion wins; the small private state file is read here like at startup.
  if (!folder && m_defaults.chooserStartFolder == luciole::ChooserStartFolder::Last) {
    luciole::StateStore state(luciole::StateStore::pathFromEnvironment());
    if (state.load()) {
      folder = state.state().chooserFolder;
    }
  }
  const auto window = canOpenWindow()
      ? createNativeWindow(std::make_unique<FileChooserSession>(std::move(request), call, m_connection, m_renderer))
      : luciole::WindowId{0};
  if (!window) {
    call->fail();
    throw std::runtime_error("Cannot create a Luciole window.");
  }
  auto& target = *m_windows.at(window);
  const auto tab = newTab(window, std::move(folder));
  if (!tab) {
    call->fail();
    target.surface().close();
    throw std::runtime_error(kNoPageForWindow);
  }
  target.attachChooser(*m_pages.at(tab));
  selectTab(window, tab);
}

bool WorkspaceApplication::hasWindows() const {
  return std::ranges::any_of(m_windows, [](const auto& item) {
    return item.second->surface().isRunning() || item.second->surface().modalReplyPending();
  });
}

void WorkspaceApplication::focus(wl_surface* surface, bool entered) {
  for (const auto& [id, window] : m_windows) {
    if (window->surface().wlSurface() != surface) {
      continue;
    }
    if (entered) {
      m_focused = id;
    }
    window->focusChanged(entered);
    return;
  }
}

void WorkspaceApplication::outputChanged(wl_output* output) {
  for (auto& [id, window] : m_windows) {
    (void)id;
    auto& surface = window->surface();
    if (m_connection.outputForSurface(surface.wlSurface()) == output) {
      surface.onSurfaceOutputEnter(surface.wlSurface(), output);
    }
  }
  for (auto& [id, page] : m_pages) {
    (void)id;
    page->outputChanged(output);
  }
}

void WorkspaceApplication::iconsChanged() {
  updateIconColorScheme();
  m_icons.invalidate();
  for (auto& [id, page] : m_pages) {
    (void)id;
    page->iconThemeChanged();
  }
}

void WorkspaceApplication::fontChanged() {
  for (auto& [id, page] : m_pages) {
    (void)id;
    page->fontChanged();
  }
  for (auto& [id, window] : m_windows) {
    (void)id;
    window->surface().requestLayout();
  }
}

bool WorkspaceApplication::updateIconColorScheme() {
  auto roots = IconResolver::colorSchemeThemeRoots();
  if (roots == m_iconColorSchemeRoots && (roots.empty() || palette == m_iconColorSchemePalette)) {
    return false;
  }
  m_icons.setColorScheme(roots, iconColorSchemeStylesheet(palette));
  m_iconColorSchemeRoots = std::move(roots);
  m_iconColorSchemePalette = palette;
  return true;
}

bool WorkspaceApplication::running() {
  const bool quitting = g_stopRequested != 0;
  bool savedFinal = false;
  bool live = false;
  for (auto& [id, window] : m_windows) {
    if (quitting && window->surface().isRunning()) {
      window->surface().close();
    }
    if (!window->surface().isRunning() && !window->closed()) {
      if (!window->chooser() && !savedFinal) {
        // Several close events and a quit signal may arrive together. Choose before removing any pages.
        const auto surviving = browsingWindow();
        if (quitting || !surviving) {
          m_session.finish(browsingWindow(true));
          savedFinal = true;
        } else {
          m_session.windowClosed(id, surviving);
        }
      }
      window->setClosed();
      // Leave the workspace before the pages close their dialogs, so a job that applies changes keeps running.
      if (auto found = m_model.windows().find(id); found != m_model.windows().end()) {
        const auto panes = found->second.panes;
        for (const auto& pane : panes) {
          for (auto tab : pane.tabs) {
            m_model.close(tab);
          }
        }
        m_model.removeWindow(id);
      }
      window->releasePages();
    }
    live |= window->surface().isRunning();
  }
  // Without a window every job is cancelled, as closing the last window always did; the application exits once
  // they stop.
  if (!live) {
    // Retire drag sources before archive jobs clean the stages their exports point to.
    m_clipboard.cancelDrag(true);
    m_hub.shutdown();
  }
  m_hub.update(m_focused);
  bool busy = (live ? m_hub.busy() : m_hub.shutdownPending()) || m_thumbnails.clearing() || m_pins.pending();
  for (const auto& [id, window] : m_windows) {
    (void)id;
    busy |= window->surface().modalReplyPending();
  }
  for (auto& [id, page] : m_pages) {
    if (!live) {
      page->shutdown();
    } else if (!m_model.owner(id)) {
      for (auto& [windowId, window] : m_windows) {
        if (window->surface().isRunning()) {
          (void)windowId;
          if (page->boundSurface() != &window->surface()) {
            page->rebind(window->surface(), window->dispatcher());
          }
          break;
        }
      }
    }
    bool visible = false;
    for (const auto& [windowId, window] : m_windows) {
      (void)windowId;
      visible |= window->shows(id);
    }
    if (live && !visible) {
      page->pumpJobs();
    }
    busy |= page->busy();
  }
  // Closed pages go now: their jobs belong to the hub, which already handed them to another page.
  std::vector<luciole::TabId> retired;
  for (auto& [id, page] : m_pages) {
    const bool referenced = m_model.owner(id) || std::ranges::contains(m_model.closed(), m_model.tabFor(id));
    const bool mounted = std::ranges::any_of(m_windows, [id](const auto& item) { return item.second->shows(id); });
    if (!referenced && !mounted) {
      page->shutdown();
      retired.push_back(id);
    }
  }
  for (auto id : retired) {
    m_pages.erase(id);
  }
  if (live) {
    std::vector<luciole::WindowId> retiredWindows;
    for (const auto& [id, window] : m_windows) {
      if (window->closed()
          && !window->surface().modalReplyPending()
          && std::ranges::none_of(m_pages, [&](const auto& item) {
               return item.second->boundSurface() == &window->surface();
             })) {
        retiredWindows.push_back(id);
      }
    }
    for (auto id : retiredWindows) {
      m_windows.erase(id);
    }
  }
  return live || busy;
}

void WorkspaceApplication::keyboard(const KeyboardEvent& event) {
  if (event.pressed) {
    for (const auto& [id, window] : m_windows) {
      (void)id;
      window->dismissTooltip();
      window->surface().requestUpdate();
    }
  }
  const auto found = m_windows.find(m_focused);
  auto* focused = found != m_windows.end() ? found->second.get() : nullptr;
  const auto* focusedPage = focused && !focused->closed() ? focused->activePage() : nullptr;
  const bool capturingPopup = focusedPage && focusedPage->popupCapturesAllKeys();
  // Quit is handled before popup routing, unless a popup captures every key.
  if (event.pressed
      && !event.preedit
      && !capturingPopup
      && focused
      && !focused->closed()
      && !focused->chooser()
      && luciole::keybindMatches(luciole::KeybindCommand::Quit, event.sym, event.modifiers)) {
    g_stopRequested = 1;
    focused->surface().requestUpdate();
    return;
  }
  if (focused && focused->chooser() && focused->chooser()->keyboard(event)) {
    return;
  }
  for (auto& [id, page] : m_pages) {
    if (page->popupOwns(m_connection.lastKeyboardSurface())) {
      (void)id;
      page->keyboard(event);
      return;
    }
  }
  if (focused) {
    focused->keyboard(event);
  }
}

void WorkspaceApplication::pointer(const PointerEvent& event) {
  for (auto& [id, window] : m_windows) {
    (void)id;
    if (window->chooser() && window->chooser()->pointer(event)) {
      return;
    }
  }
  for (auto& [id, page] : m_pages) {
    if (page->popupOwns(event.surface)) {
      (void)id;
      page->pointer(event);
      return;
    }
  }
  for (auto& [id, window] : m_windows) {
    if (window->surface().wlSurface() != event.surface) {
      continue;
    }
    if (window->closed()) {
      return;
    }
    if ((event.type == PointerEvent::Type::Button && event.pressed)
        || (event.type != PointerEvent::Type::Leave && m_connection.lastKeyboardSurface() == event.surface)) {
      m_focused = id;
    }
    window->pointer(event);
    return;
  }
}

BrowserPage& WorkspaceApplication::page(luciole::TabId tab) { return *m_pages.at(tab); }

BrowserWindow& WorkspaceApplication::window(luciole::WindowId id) { return *m_windows.at(id); }

BrowserPage* WorkspaceApplication::popupOn(const luciole::WindowSurface& surface) {
  for (auto& [id, page] : m_pages) {
    (void)id;
    if (page->popup() && page->boundSurface() == &surface) {
      return page.get();
    }
  }
  return nullptr;
}

void WorkspaceApplication::windowConfigured(const luciole::WindowSurface& surface) {
  for (auto& [id, page] : m_pages) {
    (void)id;
    if (page->boundSurface() == &surface) {
      page->configurationChanged();
    }
  }
}

void WorkspaceApplication::windowPresented() {
  // Device rows follow the first frame instead of delaying it.
  if (!m_drivesStarted) {
    m_drivesStarted = true;
    m_drives.start();
    luciole::startupTrace("drives-started");
  }
}

void WorkspaceApplication::clearExternalDrops() {
  for (auto& [id, page] : m_pages) {
    (void)id;
    page->clearExternalDrop();
  }
}

bool WorkspaceApplication::canOpenWindow() const {
  return m_model.openTabCount() < luciole::TabWorkspace::tabLimit && freePages() > 0;
}

luciole::WindowId WorkspaceApplication::newWindow(bool detached) {
  // Check the shared limits before creating a Wayland surface.
  return detached || canOpenWindow() ? createNativeWindow(nullptr) : 0;
}

luciole::WindowId WorkspaceApplication::createNativeWindow(std::unique_ptr<FileChooserSession> chooser) {
  const auto id = m_model.addWindow();
  m_windows.emplace(
      id,
      std::make_unique<BrowserWindow>(
          id, m_connection, m_renderer, m_animations, m_input, static_cast<BrowserWindowHost&>(*this), m_commands,
          m_model, m_defaults, std::move(chooser)
      )
  );
  m_focused = id;
  return id;
}

luciole::WindowId WorkspaceApplication::browsingWindow(bool includeClosing) const {
  luciole::WindowId first = 0;
  for (const auto& [id, window] : m_windows) {
    if (window->closed()
        || window->chooser()
        || (!includeClosing && !window->surface().isRunning())
        || !m_model.windows().contains(id)) {
      continue;
    }
    if (id == m_focused) {
      return id;
    }
    if (!first) {
      first = id;
    }
  }
  return first;
}

luciole::WindowId WorkspaceApplication::nextBrowsingWindow(luciole::WindowId window) const {
  luciole::WindowId first = 0;
  for (const auto& [id, candidate] : m_windows) {
    if (id == window || candidate->closed() || candidate->chooser()) {
      continue;
    }
    if (id > window) {
      return id;
    }
    if (!first) {
      first = id;
    }
  }
  return first;
}

luciole::TabId WorkspaceApplication::newTab(
    luciole::WindowId window, std::optional<luciole::Location> location, PageSource source, luciole::TabId origin,
    bool activate
) {
  if (freePages() == 0) {
    return 0;
  }
  const auto previous = origin ? origin : m_model.windows().at(window).active;
  const auto id = m_model.addTab(window, activate, origin);
  if (!id) {
    return 0;
  }
  return createPage(window, id, std::move(location), previous, source);
}

luciole::TabId
WorkspaceApplication::newPane(luciole::WindowId window, std::optional<luciole::Location> location, PageSource source) {
  if (freePages() == 0) {
    return 0;
  }
  const auto previous = m_model.windows().at(window).active;
  const auto id = m_model.addPane(window);
  if (!id) {
    return 0;
  }
  return createPage(window, id, std::move(location), previous, source);
}

luciole::TabId WorkspaceApplication::createPage(
    luciole::WindowId window, luciole::TabId id, std::optional<luciole::Location> location, luciole::TabId previous,
    PageSource source
) {
  auto& host = *m_windows.at(window);
  auto settings = previous ? m_pages.at(previous)->options() : m_defaults;
  // File pickers keep their own layout, apart from the browser's.
  if (host.chooser()) {
    settings.sort = settings.chooserSort;
    settings.viewMode = settings.chooserViewMode;
    settings.showHidden = settings.chooserShowHidden;
    settings.gridIconSize = settings.chooserGridIconSize;
    settings.listIconSize = settings.chooserListIconSize;
  }
  auto page = std::make_unique<BrowserPage>(
      m_connection, m_renderer, m_input, settings, m_clipboard, host.surface(), host.dispatcher(), m_animations, m_pins,
      m_drives, m_icons, m_thumbnails, m_preferences, host.chooser() ? nullptr : &m_folderViews, m_recentFiles, m_hub,
      id
  );
  page->setHasOther([this, id] {
    const auto owner = m_model.owner(id);
    return owner && m_model.other(*owner).has_value();
  });
  page->setWorkspaceRequest([this, id](WorkspaceCommand command, std::optional<luciole::Location> destination) {
    if (auto owner = m_model.owner(id)) {
      m_commands.defer(*owner, id, command, std::move(destination));
    }
  });
  page->setOperationRequest([this](luciole::JobId target, bool retry) {
    const std::weak_ptr<int> lifetime = m_lifetime;
    DeferredCall::callLater([this, lifetime, target, retry] {
      if (lifetime.expired()) {
        return;
      }
      const auto* job = m_hub.find(target);
      const auto activePage = job ? m_hub.owner(*job) : 0;
      const auto activeWindow = m_model.owner(activePage);
      if (!activeWindow || !m_pages.contains(activePage)) {
        return;
      }
      selectTab(*activeWindow, activePage);
      m_model.focus(*activeWindow, activePage);
      m_pages.at(activePage)->reviewOperation(target, retry);
      m_windows.at(*activeWindow)->surface().requestLayout();
      m_connection.activateSurface(m_windows.at(*activeWindow)->surface().wlSurface());
    });
  });
  page->popups().setAvailable([this, id] {
    const auto activePage = m_pages.find(id);
    if (activePage == m_pages.end()) {
      return false;
    }
    for (const auto& [other, value] : m_pages) {
      if (other != id && value->boundSurface() == activePage->second->boundSurface() && value->popup()) {
        return false;
      }
    }
    return true;
  });
  page->setForeignDrop([this, id](float x, float y) -> std::optional<std::pair<luciole::Location, LayoutRect>> {
    const auto owner = m_model.owner(id);
    if (!owner) {
      return std::nullopt;
    }
    return m_windows.at(*owner)->foreignDrop(id, x, y);
  });
  if (!location) {
    page->browser().home();
  } else if (source == PageSource::Launch) {
    page->openLaunchLocation(*location);
  } else {
    page->open(*location);
  }
  if (source == PageSource::Duplicate) {
    page->duplicateFrom(*m_pages.at(previous));
  }
  if (!host.chooser()) {
    page->setLocationChangedCallback(
        [this, id] {
          if (const auto owner = m_model.owner(id)) {
            sessionChanged(*owner);
          }
        },
        std::move(location)
    );
  }
  m_pages.emplace(id, std::move(page));
  host.surface().requestLayout();
  return id;
}

void WorkspaceApplication::selectTab(luciole::WindowId window, luciole::TabId tab) {
  if (m_model.select(window, tab)) {
    m_windows.at(window)->surface().requestLayout();
    m_focused = window;
  }
}

std::optional<luciole::SavedWindow> WorkspaceApplication::savedWindow(luciole::WindowId window) const {
  const auto found = m_model.windows().find(window);
  if (found == m_model.windows().end() || !found->second.active) {
    return std::nullopt;
  }
  const auto& view = found->second;
  luciole::SavedWindow saved;
  if (view.hasPaneTabs()) {
    saved.split = luciole::SavedSplit{.firstSecondary = view.panes[0].tabs.size()};
  }
  for (const auto& pane : view.panes) {
    for (const auto tab : pane.tabs) {
      const auto layout = m_model.layout(tab);
      const auto& location = m_pages.at(layout.primary)->sessionLocation();
      if (!location) {
        return std::nullopt;
      }
      if (layout.active == view.active) {
        saved.activeTab = saved.tabs.size();
      } else if (tab == pane.selected && saved.split) {
        saved.split->otherTab = saved.tabs.size();
      }
      luciole::SavedTab entry{.primary = *location, .secondary = std::nullopt};
      if (layout.secondary) {
        entry.secondary = m_pages.at(layout.secondary)->location();
        if (!entry.secondary) {
          return std::nullopt;
        }
        if (layout.active == layout.secondary) {
          entry.activePane = luciole::ActivePane::Secondary;
        }
      }
      saved.tabs.push_back(std::move(entry));
    }
  }
  return saved;
}

bool WorkspaceApplication::restoreLastWindow(luciole::WindowId window) {
  const auto* restorable = m_session.restorable();
  if (!restorable) {
    return false;
  }
  const auto& saved = *restorable;
  const auto tabs = m_model.restore(window, saved, freePages());
  if (tabs.empty()) {
    return false;
  }
  for (std::size_t i = 0; i < tabs.size(); ++i) {
    const auto& entry = saved.tabs[i];
    createPage(window, tabs[i].primary, entry.primary, 0, PageSource::Folder);
    if (tabs[i].secondary) {
      createPage(window, tabs[i].secondary, entry.secondary, 0, PageSource::Folder);
    }
  }
  m_session.restored();
  return true;
}

void WorkspaceApplication::sessionChanged(luciole::WindowId window) {
  const auto found = m_windows.find(window);
  if (found != m_windows.end() && !found->second->closed() && !found->second->chooser()) {
    m_session.changed(window);
  }
}

void WorkspaceApplication::displayLost() {
  m_preferences.setChangedCallback({});
  m_session.finish(browsingWindow(true));
  m_pins.finishPendingWrites();
}

std::string WorkspaceApplication::tabTitle(luciole::TabId tab) const {
  return m_pages.at(m_model.layout(tab).active)->title();
}

std::optional<luciole::Location> WorkspaceApplication::tabLocation(luciole::TabId tab) const {
  return m_pages.at(m_model.layout(tab).active)->location();
}

LayoutRect WorkspaceApplication::paneTabBounds(luciole::TabId page) const { return m_pages.at(page)->paneTabBounds(); }
