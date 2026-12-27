#include "app/page/browser_page.h"

#include "app/startup_trace.h"
#include "app/workspace_layout.h"
#include "browser/action_registry.h"
#include "browser/browser_controller.h"
#include "browser/location_presentation.h"
#include "browser/path_completion.h"
#include "browser/tab_workspace.h"
#include "clipboard/text_clipboard.h"
#include "config/keybinds.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "core/ui_phase.h"
#include "fs/drive_monitor.h"
#include "i18n/i18n.h"
#include "operations/empty_trash_service.h"
#include "operations/trash_service.h"
#include "platform/desktop_integration.h"
#include "platform/file_launcher.h"
#include "render/animation/animation_manager.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "thumbnails/metadata_probe.h"
#include "thumbnails/preview_service.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/browser/file_icon.h"
#include "ui/browser/file_view.h"
#include "ui/browser/places_sidebar.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/input.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/side_list_metrics.h"
#include "ui/controls/tooltip_presenter.h"
#include "ui/dialogs/name_dialog.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"
#include "wayland/text_input_service.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

BrowserPage::BrowserPage(
    WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput,
    const luciole::BrowserSettings& settings, luciole::WaylandTextClipboard& clipboard, luciole::WindowSurface& surface,
    InputDispatcher& dispatcher, AnimationManager& animations, luciole::PinService& pins, luciole::DriveMonitor& drives,
    luciole::FileIconCache& icons, luciole::ThumbnailService& thumbnails, luciole::ViewPreferenceWriter& preferences,
    luciole::FolderViewService* folderViews, luciole::RecentFiles& recentFiles, OperationHub& hub, luciole::TabId id
)
    : m_connection(connection), m_renderer(renderer), m_textInput(textInput), m_animations(animations),
      m_surface(&surface), m_dispatcher(&dispatcher),
      m_browser(settings.sort, settings.showHidden, settings.showBackups, &luciole::probeEntryMediaFacts),
      m_icons(icons), m_thumbnails(thumbnails),
      m_listAdapter(
          m_browser, m_icons, m_thumbnails, luciole::ViewMode::List,
          [this] { return m_connection.keyboardModifiers(); }, [this] { return m_fileKeys.showsCursor(); }
      ),
      m_gridAdapter(
          m_browser, m_icons, m_thumbnails, luciole::ViewMode::Grid,
          [this] { return m_connection.keyboardModifiers(); }, [this] { return m_fileKeys.showsCursor(); }
      ),
      m_preferences(preferences), m_pins(pins), m_folderViews(folderViews), m_drives(drives), m_hub(hub),
      m_jobs(hub, id), m_recentController(*this, recentFiles, settings.rememberRecent), m_clipboard(clipboard),
      m_workspaceId(id), m_settings(
                             *this, preferences, settings,
                             {.browser = m_browser,
                              .miller = m_miller,
                              .listAdapter = m_listAdapter,
                              .gridAdapter = m_gridAdapter,
                              .launcher = m_launcher,
                              .preview = m_preview,
                              .terminal = m_terminal,
                              .thumbnails = m_thumbnails},
                             {.archive = m_archiveController,
                              .dialog = m_settingsController,
                              .folderView = m_folderView,
                              .header = m_detailsHeader,
                              .keys = m_fileKeys,
                              .operations = m_operations,
                              .pane = m_pane,
                              .recent = m_recentController,
                              .sidebar = m_sidebar,
                              .toolbar = m_toolbar,
                              .view = m_view,
                              .zoom = m_zoom}
                         ) {
  m_miller.setMediaFactsCheck(&luciole::probeEntryMediaFacts);
  m_browser.setFolderViews(m_folderViews);
  m_settings.load(settings);
  m_preview.setChangedCallback([this] {
    m_surface->requestLayout();
    m_popup.requestLayout();
  });
  m_thumbnailClearing = m_thumbnails.clearing();
  m_thumbnailError = m_thumbnails.error();
  m_browser.setCaptureViewport([this] { return m_view.viewport(); });
  m_browser.setChangedCallback([this] {
    reportLocation();
    m_browserDirty = true;
    if (const auto& snapshot = m_browser.model().snapshot(); snapshot.status == luciole::DirectoryStatus::Ready) {
      luciole::startupListingReady(snapshot.entries.size());
    }
    m_surface->requestUpdate();
  });
  m_browser.setFileActivatedCallback([this](const luciole::Location& location) { m_launcher.open(location); });
  m_folderIconController.setOnChanged([this](const luciole::Location& folder) {
    m_propertiesController.refreshFolderIcon(folder);
  });
  m_miller.setChangedCallback([this] {
    reportLocation();
    m_browserDirty = true;
    m_surface->requestUpdate();
  });
  m_miller.setFileActivatedCallback([this](const luciole::Location& target) { m_launcher.open(target); });
  m_miller.setRootCallback([this](const luciole::Location& location) {
    return m_pins.contains(location)
        || std::ranges::any_of(m_drives.drives(), [&](const auto& drive) { return drive.root == location; });
  });
  m_launcher.setActivationProvider([this](const std::string& appId, luciole::FileLauncher::ActivationReply reply) {
    m_connection.extension<luciole::DesktopIntegration>().requestActivation(
        m_surface->wlSurface(), m_connection.lastInputSerial(), appId, std::move(reply)
    );
  });
  m_launcher.setChangedCallback([this](const std::string& error) {
    m_statusBar.setMessage(error.empty() ? "" : i18n::tr("view.error.open-failed", "error", error));
    m_aboutController.launcherChanged(error);
    m_browserDirty = true;
    m_surface->requestUpdate();
  });
  m_pane.connect();
  m_hub.attach(m_workspaceId, *this);
}

luciole::BrowserController& BrowserPage::browser() { return m_miller.enabled() ? m_miller.active() : m_browser; }

const luciole::BrowserController& BrowserPage::browser() const {
  return m_miller.enabled() ? m_miller.active() : m_browser;
}

luciole::BrowserController& BrowserPage::locationBrowser() {
  return m_miller.enabled() ? *m_miller.columns().back()->browser : m_browser;
}

const luciole::BrowserController& BrowserPage::locationBrowser() const {
  return m_miller.enabled() ? *m_miller.columns().back()->browser : m_browser;
}

BrowserPage::~BrowserPage() {
  m_hub.detach(m_workspaceId);
  m_dragDrop.stop();
  m_transferController.stopProgress();
  m_browser.setChangedCallback({});
  m_miller.setChangedCallback({});
  m_miller.setFileActivatedCallback({});
  m_browser.setFileActivatedCallback({});
  m_launcher.setChangedCallback({});
  m_preview.setChangedCallback({});
  m_preview.clear();
  m_renameController.cancelFileRename(false);
  m_popup.close();
  m_archiveController.close();
  m_diskUsageController.close();
  unmount();
  m_root = nullptr;
  m_detachedRoot.reset();
}

void BrowserPage::iconThemeChanged() {
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::fontChanged() {
  m_browserDirty = true;
  m_surface->requestLayout();
  m_popup.requestLayout();
}

void BrowserPage::openLaunchLocation(const luciole::Location& location) {
  browser().openLaunchLocation(location, [this](const luciole::Location& archive) {
    m_archiveController.browse(archive);
  });
}

bool BrowserPage::busy() const {
  return m_preview.busy()
      || m_preferences.busy()
      || m_pins.busy()
      || m_launcher.busy()
      || m_programs.busy()
      || m_transferController.pastePending()
      || m_transferController.extractionPending();
}

void BrowserPage::shutdown() {
  m_programs.cancel();
  m_preview.clear();
  m_transferController.cancelPaste();
  m_transferController.cancelExtraction();
  m_launcher.cancelApplications();
}

void BrowserPage::jobChanged(OperationJob& job) {
  m_transferController.updateOperationProgress();
  switch (job.kind()) {
  case JobKind::Transfer:
    m_transferController.transferChanged(job);
    break;
  case JobKind::Archive:
    m_archiveController.changed(job);
    break;
  case JobKind::Trash:
    m_trashController.trashChanged(job);
    break;
  case JobKind::Restore:
    m_trashController.restoreChanged(job);
    break;
  case JobKind::EmptyTrash:
    m_trashController.emptyTrashChanged(job);
    break;
  case JobKind::Rename:
    m_renameController.changed(job);
    break;
  case JobKind::BatchRename:
    m_batchRename.changed(job);
    break;
  case JobKind::Permission:
    m_propertiesController.changed(job);
    break;
  case JobKind::Create:
    m_createController.changed(job);
    break;
  }
  m_diskUsageController.jobsChanged();
  if (job.kind() == JobKind::Trash) {
    const auto status = job.service<luciole::TrashService>().snapshot().status;
    if (status == luciole::TrashStatus::Finished
        || status == luciole::TrashStatus::Error
        || status == luciole::TrashStatus::Cancelled) {
      m_sidebar.refreshTrashAvailabilityAfterJob(job.id());
      m_diskUsageController.onTrashFinished(job.id());
    }
  } else if (job.kind() == JobKind::EmptyTrash) {
    const auto status = job.service<luciole::EmptyTrashService>().snapshot().status;
    if (status == luciole::EmptyTrashStatus::Finished
        || status == luciole::EmptyTrashStatus::Error
        || status == luciole::EmptyTrashStatus::Cancelled) {
      m_sidebar.refreshTrashAvailabilityAfterJob(job.id());
      m_diskUsageController.onTrashFinished(job.id());
    }
  } else if (job.kind() == JobKind::Restore && job.ran() && !job.running()) {
    m_sidebar.refreshTrashAvailabilityAfterJob(job.id());
  }
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::thumbnailsChanged() {
  if (m_thumbnailClearing != m_thumbnails.clearing() || m_thumbnailError != m_thumbnails.error()) {
    m_thumbnailClearing = m_thumbnails.clearing();
    m_thumbnailError = m_thumbnails.error();
    m_settingsController.markDirty();
  }
  m_preview.thumbnailsChanged();
  m_surface->requestLayout();
}

void BrowserPage::leaveDrive(const luciole::Location& root) {
  const auto inside = [&](const luciole::Location& location) {
    return location == root || location.uri().starts_with(root.uri() + (root.uri().ends_with('/') ? "" : "/"));
  };
  const auto affected = [&](const luciole::BrowserController& controller) {
    const auto& location = controller.model().snapshot().location;
    return location
        && (inside(*location)
            || (controller.searchRecursive()
                && !controller.searchQuery().empty()
                && root.uri().starts_with(location->uri() + (location->uri().ends_with('/') ? "" : "/"))));
  };
  if (affected(m_browser)
      || std::ranges::any_of(m_miller.columns(), [&](const auto& column) { return affected(*column->browser); })) {
    m_renameController.cancelFileRename(false);
    m_preview.clear();
    m_retiringPreview = root;
    m_previewController.hidePane();
    m_miller.clear();
    m_miller.collectRetired();
    auto destination = luciole::Location::fromPath(g_get_home_dir());
    m_browser.open(inside(destination) ? luciole::Location::fromPath("/") : destination);
  }
  m_browser.releaseLocation(root);
  for (const auto& column : m_miller.columns()) {
    column->browser->releaseLocation(root);
  }
  if (m_sidebar.hasPlaces()) {
    m_sidebar.places().releaseLocation(root);
  }
  m_thumbnails.releaseLocation(root);
}

bool BrowserPage::driveReadersBusy(const luciole::Location& root) const {
  return m_thumbnails.readingLocation(root) || (m_retiringPreview == root && m_preview.busy());
}

void BrowserPage::transfersFinished(const std::vector<luciole::TransferResult>& results) {
  m_updates.transfersFinished(results);
}

void BrowserPage::locationsChanged(
    std::span<const luciole::Location> locations, bool metadataOnly, bool includeMonitored
) {
  m_updates.locationsChanged(locations, metadataOnly, includeMonitored);
}

void BrowserPage::aliasesChanged(
    std::span<const luciole::Location> originalLocations, std::span<const luciole::NativeMutationAlias> aliases,
    bool metadataOnly, bool includeMonitored
) {
  m_updates.aliasesChanged(originalLocations, aliases, metadataOnly, includeMonitored);
}

bool BrowserPage::wantsNativeAliases() const { return m_updates.wantsNativeAliases(); }

luciole::BrowserSettings BrowserPage::options() const { return m_settings.look(); }

const std::optional<luciole::Location>& BrowserPage::sessionLocation() const {
  const auto& current = locationBrowser().model().snapshot().location;
  return current ? current : m_reportedLocation;
}

void BrowserPage::setLocationChangedCallback(
    std::function<void()> callback, std::optional<luciole::Location> requested
) {
  m_reportedLocation = location();
  m_launchPending = !m_reportedLocation;
  if (m_launchPending) {
    m_reportedLocation = std::move(requested);
  }
  m_locationChanged = std::move(callback);
}

void BrowserPage::reportLocation() {
  if (!m_locationChanged) {
    return;
  }
  const auto& current = locationBrowser().model().snapshot().location;
  if (!current) {
    return;
  }
  // The folder a launch resolves to, such as the parent of an archive, is not a change.
  const bool launched = std::exchange(m_launchPending, false);
  if (current != m_reportedLocation) {
    m_reportedLocation = current;
    if (!launched) {
      m_locationChanged();
    }
  }
}

std::optional<luciole::Location> BrowserPage::location() const { return locationBrowser().model().snapshot().location; }

std::string BrowserPage::title() const {
  if (!location()) {
    return "Luciole";
  }
  return luciole::locationTitle(*location());
}

void BrowserPage::preferencesChanged(const std::string& error) {
  m_settingsController.preferencesChanged(error);
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::placesChanged() {
  m_sidebar.markDirty();
  m_miller.reroot();
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::drivesChanged() {
  placesChanged();
  m_updates.recheckLinks();
}

void BrowserPage::driveUsageChanged() {
  // Background tabs build their scene on first mount, and new drive rows read the current usage then.
  if (!m_root) {
    return;
  }
  m_sidebar.updateDriveUsage();
  m_surface->requestUpdate();
}

void BrowserPage::clipboardChanged() {
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::clearExternalDrop() {
  m_dragDrop.clearExternalDrop();
  m_updates.sync();
}

const std::vector<luciole::Bookmark>* BrowserPage::draggedFolders() const { return m_dragDrop.draggedFolders(); }

luciole::FileDropTarget BrowserPage::externalDrop(float x, float y, const std::vector<luciole::Bookmark>* pins) {
  m_dragDrop.clearExternalDrop();
  // A file picker returns files to its caller; it never receives transfers.
  if (!m_visible || choosing() || overlay() || popup() || m_renameController.editingFile()) {
    m_updates.sync();
    return {};
  }
  m_pointer.moveTo(x, y);
  auto target = m_dragDrop.externalDrop(x, y, pins);
  m_updates.sync();
  return target;
}

luciole::FileDropTarget BrowserPage::externalDestination(const luciole::Location& destination, LayoutRect rect) {
  return m_dragDrop.externalDestination(destination, rect);
}

void BrowserPage::iconsReady() {
  m_surface->requestLayout();
  if (!m_menuController.menu()) {
    m_popup.requestLayout();
  }
}

void BrowserPage::reusePlacesFrom(BrowserPage& previous) {
  m_sidebar.reuseFrom(previous.m_sidebar);
  m_updates.sync();
  previous.m_updates.sync();
}

void BrowserPage::workspaceError(const std::string& message) { actionError(message); }

bool BrowserPage::owns(const Node* node) const {
  for (; node; node = node->parent()) {
    if (node == m_root || node == m_toolbar.root() || node == m_sidebar.bundle()) {
      return true;
    }
  }
  return false;
}

void BrowserPage::focusChanged(InputArea* focused) {
  if (auto* list = m_pane.list(); list != nullptr && focused != list->focusArea()) {
    m_fileKeys.clearTypeahead();
    if (!m_renameController.editingFile()) {
      m_renameController.cancelPendingResume();
    }
  }
  m_detailsHeader.focusChanged(focused);
  syncSearchOrder();
}

void BrowserPage::syncSearchOrder() { m_pointer.syncSearchOrder(); }

bool BrowserPage::completeLocationOnTab(std::uint32_t modifiers) { return m_locationBar.completeOnTab(modifiers); }
bool BrowserPage::locationSuggestionsContain(float x, float y) const { return m_pointer.suggestionsContain(x, y); }
bool BrowserPage::inlineRenameTab(bool reverse) { return m_renameController.tabKey(reverse); }
void BrowserPage::commitInlineRename() { m_renameController.commitOrCancelInline(); }
bool BrowserPage::sidebarKey(const KeyboardEvent& event) { return m_sidebar.key(event); }
bool BrowserPage::sidebarOverlays(float x, float y) const { return m_pointer.drawerContains(x, y); }
void BrowserPage::prepareSidebar(float width) {
  m_sidebar.prepareWidth(width);
  // The window arranges the sidebar before this page's layoutFrame(): rebuild a changed Places list now, so the
  // new rows are arranged and drawn in this frame instead of waiting for the next one.
  m_sidebar.invalidate();
}
void BrowserPage::arrangeSidebar(Renderer& renderer, float top, float height) {
  m_sidebar.arrange(renderer, top, height);
}

void BrowserPage::stampFocusKeys(Node& node) {
  if (auto* area = dynamic_cast<InputArea*>(&node); area && area->tabFocusKey().empty()) {
    area->setTabFocusKey(std::format("tab:{}:{}", m_workspaceId, ++m_nextFocusKey));
  }
  for (const auto& child : node.children()) {
    stampFocusKeys(*child);
  }
}

void BrowserPage::duplicateFrom(BrowserPage& source) { browser().duplicateFrom(source.browser()); }

void BrowserPage::open(const luciole::Location& location) { browser().open(location); }

void BrowserPage::setWorkspaceRequest(
    std::function<void(WorkspaceCommand, std::optional<luciole::Location>)> callback
) {
  m_workspaceRequest = std::move(callback);
}

void BrowserPage::reviewOperation(luciole::JobId id, bool retry) {
  m_pendingOperation = std::pair(id, retry);
  requestSync();
}

void BrowserPage::windowFocusChanged(bool entered) {
  if (!m_popup.surface()) {
    return;
  }
  if (!entered) {
    m_popup.dispatcher().pointerLeave();
    // Grabbing menus and dialog dropdowns take keyboard focus from the parent when they map (KWin, Hyprland), so
    // this leave is often their own; the compositor dismisses them when focus really moves to another client.
    return;
  }
  m_popup.takeTextInput();
}

void BrowserPage::windowVisibilityChanged(bool visible) { m_updates.windowVisibilityChanged(visible); }

void BrowserPage::configurationChanged() {
  m_operations.parentConfigured();
  m_dragDrop.clearExternalDrop();
  m_locationBar.cancelBlankClick();
  m_popup.parentConfigured();
  if (m_sidebar.resizing() || m_detailsHeader.gestureActive() || m_pane.resizing()) {
    dispatcher().cancelPointerCapture();
  }
}

void BrowserPage::setHasOther(std::function<bool()> callback) { m_hasOther = std::move(callback); }

void BrowserPage::setForeignDrop(
    std::function<std::optional<std::pair<luciole::Location, LayoutRect>>(float, float)> callback
) {
  m_dragDrop.setForeignDrop(std::move(callback));
}

bool BrowserPage::popupOwns(wl_surface* surface) const { return m_pointer.popupOwns(surface); }

bool BrowserPage::popupCapturesAllKeys() const {
  const InputArea* focused = m_popup.dispatcher().focusedArea();
  return focused != nullptr && focused->capturesAllKeys();
}

bool BrowserPage::popup() const { return m_popup.surface() != nullptr || m_textMenu.isOpen(); }

// Modal dialogs and quick preview dim the window; menus, popovers and other outside-click dialogs leave it undimmed.
bool BrowserPage::dimsWindow() const {
  return popup()
      && m_popup.dialogOpen()
      && (m_popup.dismissal() == PopupDismiss::Explicit || m_popup.content().kind() == ActivePopup::Kind::QuickPreview);
}

bool BrowserPage::overlay() const { return m_archiveController.open() || m_diskUsageController.open(); }

void BrowserPage::overlayNavigate(bool back) {
  if (m_archiveController.open()) {
    m_archiveController.navigateHistory(back);
  } else if (m_diskUsageController.open()) {
    m_diskUsageController.navigateHistory(back);
  }
}

bool BrowserPage::previewVisible() const { return m_settings.previewEnabled() && !overlay(); }

int BrowserPage::previewWidth() const { return m_settings.value().previewWidth; }

float BrowserPage::previewAreaWidth() const {
  return m_previewController.bounds() ? m_previewController.bounds()->width : 0;
}

void BrowserPage::savePreviewWidth(int width) { m_settings.savePreviewWidth(width); }

void BrowserPage::setPreviewBounds(std::optional<LayoutRect> bounds) { m_previewController.setBounds(bounds); }

void BrowserPage::layoutNavigation(Renderer& renderer) {
  if (!m_toolbar.root()->visible()) {
    return;
  }
  auto& toolbar = *m_toolbar.root();
  toolbar.arrange(renderer, {toolbar.x(), toolbar.y(), toolbar.width(), toolbar.height()});
  if (m_locationBar.layoutBreadcrumbs(renderer)) {
    m_dragDrop.requestDropRefresh();
  }
  m_locationBar.layoutCompletions(renderer);
  m_dragDrop.refreshDrop();
}

bool BrowserPage::dragging() const { return m_dragDrop.dragging(); }

bool BrowserPage::contains(float x, float y) const { return m_body && m_body->containsScenePoint(x, y); }

luciole::WindowSurface* BrowserPage::boundSurface() const { return m_surface; }

void BrowserPage::rebind(luciole::WindowSurface& surface, InputDispatcher& dispatcher) {
  deactivate();
  m_surface = &surface;
  m_dispatcher = &dispatcher;
}

LayoutRect BrowserPage::paneTabBounds() const {
  float x = 0, y = 0;
  Node::absolutePosition(m_paneTitle, x, y);
  return {x, y + (m_paneTitle->height() - kTabStripHeight) * 0.5F, m_paneTitle->width(), kTabStripHeight};
}

void BrowserPage::prepare(LayoutRect bounds, bool active, bool roundCorner, bool showTabs) {
  m_pageBounds = bounds;
  if (!m_visible) {
    m_visible = true;
    m_settings.syncClock();
    m_view.invalidate();
    m_view.position().restore(m_inactiveViewport);
  }
  m_updates.refreshIfStale();
  m_updates.sync();
  const bool split = m_hasOther && m_hasOther();
  m_paneHeader->setVisible(split);
  m_paneHeader->setParticipatesInLayout(split);
  m_paneTitle->setText(showTabs ? std::string{} : title());
  m_paneTitle->setColor(colorSpecFromRole(active ? ColorRole::Primary : ColorRole::OnSurfaceVariant));
  prepareFrame(true, true);
  stampFocusKeys(*m_root);
  stampFocusKeys(*m_toolbar.root());
  stampFocusKeys(*m_sidebar.bundle());
  // Panes are part of the flush content plane; the split view marks the active pane with the window's top bar.
  m_body->clearBorder();
  if (roundCorner) {
    m_body->setStyleRadii(Radii(Style::radiusXl, 0, 0, 0));
  } else {
    m_body->setRadii(Radii(0, 0, 0, 0));
  }
  if (active && !m_active) {
    m_active = true;
    // A press or Tab that activated the pane already focused inside it; otherwise bring back its last focus.
    if (!owns(dispatcher().focusedArea()) && m_stashedFocus) {
      dispatcher().restoreTabFocus(*m_stashedFocus);
    }
    if (!owns(dispatcher().focusedArea())) {
      dispatcher().setFocus(m_pane.list()->focusArea());
    }
  } else if (!active && m_active) {
    deactivate();
  }
  m_previewController.sync();
  m_previewController.layoutPane(active && previewVisible());
}

void BrowserPage::deactivate() {
  m_pointer.deactivate();
  m_renameController.commitOrCancelInline();
  m_sidebar.dismissDrawer();
  m_dragDrop.clearExternalDrop();
  m_previewController.hidePane();
  if (m_root && owns(dispatcher().focusedArea())) {
    m_stashedFocus = dispatcher().captureTabFocus();
    dispatcher().setFocus(nullptr);
  } else if (m_active) {
    // The focus already left for another pane or the window chrome; there is no focus of this page to restore.
    m_stashedFocus.reset();
  }
  m_active = false;
  m_transferController.keepConflict();
  m_popup.close();
  m_fileKeys.clearTypeahead();
  m_dragDrop.cancelDrag();
  m_updates.sync();
}

void BrowserPage::hide() {
  deactivate();
  if (m_visible && m_pane.built()) {
    m_inactiveViewport = m_view.viewport();
    m_pane.suspend();
  }
  m_visible = false;
  m_settings.syncClock();
  m_updates.sync();
}

void BrowserPage::mount(Node& host) {
  if (m_detachedRoot) {
    host.addChild(std::move(m_detachedRoot));
  }
  m_dragDrop.mount(host);
}

void BrowserPage::unmount() {
  m_dragDrop.unmount();
  if (m_root && m_root->parent()) {
    m_detachedRoot = m_root->parent()->removeChild(m_root);
  }
}

Node* BrowserPage::root() const { return m_root; }

std::unique_ptr<Node> BrowserPage::takeToolbar() { return m_toolbar.root()->parent()->removeChild(m_toolbar.root()); }

void BrowserPage::returnToolbar(std::unique_ptr<Node> node) {
  if (node) {
    node->setVisible(false);
    m_root->addChild(std::move(node));
  }
}

void BrowserPage::takeSidebar(Node& host) { m_sidebar.take(host); }

void BrowserPage::returnSidebar() { m_sidebar.giveBack(); }

Node* BrowserPage::sidebar() const { return m_sidebar.bundle(); }

void BrowserPage::ensureScene() {
  if (!m_root) {
    UiPhaseScope phase(UiPhase::Layout);
    buildScene();
  }
}

float BrowserPage::sidebarWidth() const { return m_sidebar.width(); }

float BrowserPage::sidebarControlWidth() const { return m_sidebar.controlWidth(); }

void BrowserPage::pumpJobs() {
  if (m_root) {
    m_transferController.syncConflict();
    m_trashController.onFrame();
  }
}

void BrowserPage::workspaceMenu(
    std::vector<ContextMenuControlEntry> entries, std::function<void(int)> callback, float x, float y
) {
  m_menuController.showContextMenu(std::move(entries), std::move(callback), {x, y, 1, 1});
}

void BrowserPage::transferTo(const luciole::Location& destination, bool copy) {
  if (const auto request = std::exchange(m_pendingWorkspaceRequest, std::nullopt)) {
    m_transferController.transferTo(*request, destination, copy);
  }
}

std::optional<std::pair<luciole::Location, LayoutRect>> BrowserPage::foreignTarget(float x, float y) const {
  return m_dragDrop.foreignTarget(x, y);
}

void BrowserPage::outputChanged(wl_output* output) {
  if (m_connection.outputForSurface(m_surface->wlSurface()) == output) {
    m_surface->onSurfaceOutputEnter(m_surface->wlSurface(), output);
  }
  m_popup.outputChanged(output);
  m_submenus.outputChanged(output);
}

void BrowserPage::pointer(const PointerEvent& event) { m_pointer.handle(event); }

std::optional<luciole::FileTooltipTarget> BrowserPage::fileTooltipAt(float x, float y) const {
  if (!settings().showFileTooltips
      || !m_visible
      || overlay()
      || m_renameController.editingFile()
      || m_sidebar.drawerContains(x, y)) {
    return std::nullopt;
  }
  return m_pane.tooltipAt(x, y, m_workspaceId);
}

void BrowserPage::keyboard(const KeyboardEvent& event) { m_keyboard.handle(event); }

void BrowserPage::openDiskUsage(const luciole::Location& location) {
  if (choosing()
      || !location.isNative()
      || location.isTrash()
      || location.isRecent()
      || location == luciole::Location::network()) {
    return;
  }
  m_diskUsageController.open(location);
}

void BrowserPage::rememberChosen(const std::vector<luciole::Location>& files) {
  for (const auto& file : files) {
    m_recentController.recordUse(file);
  }
}

void BrowserPage::actionError(std::string message) {
  // The Disk Usage overlay hides the status bar, so it shows the message itself.
  if (m_diskUsageController.open()) {
    m_diskUsageController.notice(message);
  }
  m_statusBar.setMessage(std::move(message));
  m_browserDirty = true;
  m_surface->requestUpdate();
}

void BrowserPage::setActionMessage(std::string message) {
  if (m_diskUsageController.open()) {
    m_diskUsageController.notice(message);
  }
  m_statusBar.setMessage(std::move(message));
}

void BrowserPage::restorePlaceFocus(luciole::Location location) { m_sidebar.focusPlace(std::move(location)); }

PageJobs& BrowserPage::jobs() { return m_jobs; }

void BrowserPage::requestSync() {
  m_browserDirty = true;
  m_surface->requestUpdate();
}

float BrowserPage::pointerX() const { return m_pointer.x(); }

float BrowserPage::pointerY() const { return m_pointer.y(); }

ViewController& BrowserPage::view() { return m_view; }

void BrowserPage::setRenamingEntry(std::optional<luciole::EntryId> entry, bool cancelGesture) {
  m_pane.setRenamingEntry(entry, cancelGesture);
  m_updates.sync();
}

void BrowserPage::ensureNameColumnVisible() {
  if (!m_miller.enabled()) {
    m_detailsHeader.revealNameColumn();
  }
}

void BrowserPage::refreshAfterRename(
    const luciole::Location& source, std::optional<luciole::Location> revealDestination
) {
  if (revealDestination && FolderUpdates::shows(browser(), source, !m_miller.enabled())) {
    m_reveal.onReload({std::move(*revealDestination)});
  }
  m_updates.refreshRenamed(source);
}

void BrowserPage::notifyTextInputChanged(TextInputClient& client) {
  m_textInput.notifyClientStateChanged(&client, TextInputChangeCause::Other);
}

std::vector<std::string> BrowserPage::runningJobTitles() const {
  std::vector<std::string> titles;
  for (const auto& activity : m_hub.activities()) {
    if (!activity.finished) {
      titles.push_back(activity.title);
    }
  }
  return titles;
}

bool BrowserPage::visible() const { return m_visible; }

void BrowserPage::operationProgressTick() {
  m_batchRename.progressTick();
  m_propertiesController.progressTick();
  m_surface->requestUpdate();
}

void BrowserPage::setSearchRecursive(bool recursive) {
  m_browser.setSearchRecursive(recursive);
  for (const auto& column : m_miller.columns()) {
    column->browser->setSearchRecursive(recursive);
  }
}

void BrowserPage::setEntryFilter(const luciole::DirectoryModel::EntryFilter& filter) {
  m_browser.model().setEntryFilter(filter);
  for (const auto& column : m_miller.columns()) {
    column->browser->model().setEntryFilter(filter);
  }
}

void BrowserPage::applySettings(const luciole::BrowserSettings& settings, bool force) {
  if (m_settings.apply(settings, force) && m_body) {
    m_body->setFill(colorSpecFromRole(ColorRole::Surface, static_cast<float>(settings.backgroundOpacity)));
  }
}

void BrowserPage::cancelDrag() {
  m_dragDrop.cancelDrag();
  m_updates.sync();
}

void BrowserPage::syncBrowser() {
  m_propertiesController.updateApply();
  m_fileKeys.syncContext();
  if (m_pane.takeVisit()) {
    const auto& viewport = browser().viewport();
    m_view.setMode(m_miller.enabled() ? luciole::ViewMode::Miller : viewport.mode);
    m_zoom.showGridSize(viewport.iconSize);
    m_detailsHeader.setOffset(0);
    m_fileKeys.resetReveal();
  }
  m_fileKeys.applyPendingCursor();
  m_browser.setExpandableFolders(
      settings().expandableFolders && m_view.mode() == luciole::ViewMode::List && !m_miller.enabled()
  );
  const auto& model = browser().model();
  const auto& snapshot = model.snapshot();
  const bool moved = std::exchange(m_viewLocation, snapshot.location) != snapshot.location;
  // Focusing another Miller column keeps that column's own scroll position.
  const bool sameView = std::exchange(m_viewModel, &model) == &model;
  m_locationBar.syncLocation(location(), moved);
  if (moved) {
    m_renameController.cancelFileRename(false);
    m_siblingCompletion.cancel();
    if (sameView) {
      m_view.reset();
    }
  }
  m_renameController.syncInlineTarget();
  if (auto restored = browser().takeRestoredViewport()) {
    if (!restored->grouped && restored->first && restored->withinRow <= 0) {
      const auto row = model.rowOf(*restored->first);
      if (row && std::ranges::contains(model.groupStarts(), *row)) {
        restored->withinRow = -m_listAdapter.sectionHeaderHeight();
      }
    }
    m_view.position().restore(restored);
    m_view.position().forgetAnchor();
  }
  m_locationBar.sync();
  m_pane.syncCells();
  m_detailsHeader.sync(model.sort());
  m_toolbar.sync(m_folderView.sortCustomized());
  m_closePaneButton->setTooltip(
      luciole::shortcutTooltip(i18n::tr("view.pane.close"), luciole::KeybindCommand::ClosePane)
  );
  m_sidebar.sync(snapshot.location);
  m_statusBar.sync(m_miller.enabled());
  m_pane.syncRows();
  m_batchRename.revealRenamed(*m_pane.list());
  m_reveal.sync();
}

void BrowserPage::prepareFrame(bool, bool layout) {
  if (!m_renderer.makeCurrent(m_surface->renderTarget())) {
    return;
  }
  auto& renderer = m_surface->renderTarget().renderer();
  UiPhaseScope update(UiPhase::Update);
  if (m_root == nullptr) {
    layout = true;
    UiPhaseScope phase(UiPhase::Layout);
    buildScene();
  }
  // Settings may change the view mode or restart columns, which the steps below apply in this same frame.
  m_settingsController.onFrame();
  if (m_pane.syncMode()) {
    reportLocation();
  }
  m_pane.loadColumns();
  m_updates.sync();
  m_pane.syncFocus(m_browserDirty);
  if (m_visible && active()) {
    if (const auto pending = std::exchange(m_pendingOperation, {}); pending && m_jobs.find(pending->first)) {
      if (pending->second) {
        m_transferController.retry(pending->first);
      }
    }
  }
  m_operations.onFrame();
  m_sidebar.onFrame();
  m_mountController.onFrame();
  m_archiveController.onFrame();
  m_diskUsageController.onFrame();
  m_transferController.onFrame();
  m_transferController.syncConflict();
  m_trashController.onFrame();
  m_createController.onFrame();
  m_propertiesController.onFrame();
  m_batchRename.onFrame();
  m_renameController.onFrame();
  // A drag can finish outside the window without another hover or focus event.
  m_pointer.syncSearchOrder();
  if (m_browserDirty) {
    m_browserDirty = false;
    m_renameController.syncPlaceEditors();
    syncBrowser();
    layout = true;
  }
  if (m_locationBar.onFrame()) {
    layout = true;
  }
  if (layout) {
    layoutFrame(renderer);
  }
}

void BrowserPage::layoutFrame(Renderer& renderer) {
  UiPhaseScope phase(UiPhase::Layout);
  m_statusBar.layout(m_pageBounds.width);
  // Places changed while this frame was prepared, after the window arranged the sidebar: draw them in another frame.
  const bool placesLate = m_sidebar.invalidate();
  m_dragDrop.applyScroll();
  m_sidebar.layout();
  m_locationBar.prepareLayout();
  m_pane.applyMode();
  const float groupHeader = m_view.mode() != luciole::ViewMode::Miller ? m_listAdapter.sectionHeaderHeight() : 0.0F;
  if (const auto horizontal = m_view.position().apply(*m_pane.list(), browser().model(), groupHeader)) {
    m_detailsHeader.setOffset(*horizontal);
  }
  const bool columnOrderChanged = m_detailsHeader.applyOrder();
  const bool details = m_view.mode() == luciole::ViewMode::List && !browser().model().rows().empty();
  // List headers own their vertical insets so their labels and resize
  // markers are centered between the pane edge and the header rule.
  m_paneContentFrame->setPadding(
      details && !m_paneHeader->visible() ? 0.0F : Style::radiusMd, luciole::kSideListPadding, 0.0F,
      luciole::kSideListPadding
  );
  m_pane.root().setPadding(details ? 0.0F : Style::spaceSm, 0.0F, Style::spaceSm, 0.0F);
  m_root->arrange(
      renderer, LayoutRect{0, 0, static_cast<float>(m_surface->width()), static_cast<float>(m_surface->height())}
  );
  // A translucent overlay (background_opacity below 1) would otherwise show the panes through it.
  m_body->setVisible(!overlay());
  m_body->arrange(renderer, m_pageBounds);
  m_archiveController.layout(renderer, m_pageBounds);
  m_diskUsageController.layout(renderer, m_pageBounds);
  if (m_detailsHeader.layoutColumns(m_miller.enabled())) {
    m_root->arrange(renderer, {0, 0, static_cast<float>(m_surface->width()), static_cast<float>(m_surface->height())});
    m_body->arrange(renderer, m_pageBounds);
    m_detailsHeader.layoutHeader(renderer);
  }
  m_pane.finishLayout();
  m_updates.syncVisibleEntries();
  m_statusBar.arrange(renderer, m_pageBounds.width, m_pageBounds.height);
  const bool columnHoverDirty = m_detailsHeader.takeHoverDirty();
  if (columnOrderChanged || columnHoverDirty) {
    dispatcher().syncPointerHover();
  }
  m_detailsHeader.layoutDrag(renderer);
  m_dragDrop.refreshDrop();
  m_sidebar.layoutResizeLine(renderer);
  m_dragDrop.layout(renderer);
  m_locationBar.layoutCompletions(renderer);
  m_renameController.layoutInline(renderer);
  if (auto* client = m_renameController.focusedTextInputClient()) {
    m_textInput.notifyClientStateChanged(client, TextInputChangeCause::Other);
  }
  m_thumbnails.endFrame();
  m_sidebar.restoreFocus(m_popup.surface() != nullptr || overlay() || m_renameController.editingFile() || !m_active);
  m_fileKeys.notifyStateChanged();
  if (placesLate) {
    m_surface->requestUpdate();
  }
}

void BrowserPage::buildScene() {
  uiAssertNotRendering("Window::buildScene");
  // Every page root spans the whole window (pages share one surface and one dispatcher), so the root itself must
  // not be a hit target: otherwise the active page's root would sit over the other pane and swallow its hover,
  // presses and tooltips. Only its children are hit-tested.
  class PageRoot final : public Flex {
  protected:
    bool containsLocalPoint(float, float, bool) const override { return false; }
  };
  auto root = std::make_unique<PageRoot>();
  root->setDirection(FlexDirection::Vertical);
  root->setAlign(FlexAlign::Stretch);
  root->setFillWidth(true);
  root->setFillHeight(true);
  root->addChild(m_toolbar.build());
  root->addChild(
      ui::column(
          {.out = &m_body,
           .align = FlexAlign::Stretch,
           .fill = colorSpecFromRole(ColorRole::Surface, static_cast<float>(settings().backgroundOpacity)),
           .clipChildren = true,
           .participatesInLayout = false},
          ui::column(
              {.out = &m_paneContentFrame,
               .align = FlexAlign::Stretch,
               .flexGrow = 1.0F,
               .configure =
                   [](Flex& frame) {
                     frame.setPadding(Style::radiusMd, luciole::kSideListPadding, 0.0F, luciole::kSideListPadding);
                   }},
              ui::row(
                  {.out = &m_paneHeader,
                   .align = FlexAlign::Center,
                   .gap = Style::spaceXs,
                   .paddingH = Style::spaceSm,
                   .height = 32.0F,
                   .visible = false,
                   .participatesInLayout = false},
                  ui::label(
                      {.out = &m_paneTitle,
                       .font = {.size = Style::fontSizeCaption},
                       .maxLines = 1,
                       .flexGrow = 1,
                       .configure = [](Label& label) { label.setUseMarkup(false); }}
                  ),
                  ui::button(
                      {.out = &m_closePaneButton,
                       .glyph = "x",
                       .glyphSize = Style::baseGlyphSize,
                       .controlHeight = 24.0F,
                       .variant = ButtonVariant::Ghost,
                       .tooltip =
                           luciole::shortcutTooltip(i18n::tr("view.pane.close"), luciole::KeybindCommand::ClosePane),
                       .followsCloseButtons = true,
                       .padding = Style::spaceXs,
                       .width = 24.0F,
                       .onClick =
                           [this] {
                             if (m_workspaceRequest) {
                               m_workspaceRequest(WorkspaceCommand::ClosePane, std::nullopt);
                             }
                           }}
                  )
              ),
              ui::row(
                  {.align = FlexAlign::Stretch, .clipChildren = true, .flexGrow = 1.0F}, m_sidebar.buildPlaces(),
                  m_sidebar.buildResizeHandle(), m_pane.build()
              )
          ),
          m_statusBar.build()
      )
  );
  m_detachedRoot = std::move(root);
  m_root = m_detachedRoot.get();
  m_sidebar.detach();
  m_detailsHeader.attach(*m_root);
  m_dragDrop.buildOverlay(m_animations);
  m_locationBar.buildCompletion(*m_toolbar.root());
  m_root->setAnimationManager(&m_animations);
}

ToolbarController& BrowserPage::toolbar() { return m_toolbar; }

RevealController& BrowserPage::reveals() { return m_reveal; }

float BrowserPage::gridIconSize() const { return m_zoom.gridIconSize(); }

float BrowserPage::rowIconSize() const { return m_zoom.rowIconSize(); }

PagePopup& BrowserPage::popups() { return m_popup; }

luciole::WindowSurface& BrowserPage::popupParent() { return *m_surface; }

InputDispatcher& BrowserPage::popupParentDispatcher() { return *m_dispatcher; }

void BrowserPage::popupOpening(ContextMenuControl* menu) {
  m_renameController.commitOrCancelInline();
  m_fileKeys.clearTypeahead();
  m_locationBar.clearCompletions();
  m_menuController.setMenu(menu);
  m_updates.sync();
}

void BrowserPage::popupClosing() {
  m_submenus.menuClosed();
  m_launcher.cancelApplications();
  if (!m_previewController.bounds() || !previewVisible()) {
    m_preview.clear();
  }
  m_dialogDropdown.reset();
  // A child popup goes before the dialog it sits on.
  m_textMenu.close();
}

void BrowserPage::popupReleased() {
  m_menuController.menuClosed();
  m_updates.sync();
}

void BrowserPage::popupFocusChanged(InputArea* focused) {
  m_operations.revealFocus(focused);
  m_aboutController.revealFocus(focused);
  m_applicationChooser.revealFocus(focused);
}

DialogWidth BrowserPage::dialogTier(DialogWidth tier) const {
  return m_previewController.quickPreviewExpanded() ? DialogWidth::Large : tier;
}

void BrowserPage::measuringDialog(float width, bool widthChanged) {
  // A width change moves an open dropdown's anchor.
  if (widthChanged) {
    m_dialogDropdown.closeSelectDropdown();
  }
  m_settingsController.layoutDialog(width);
  m_propertiesController.layoutDialog(width);
}

void BrowserPage::popupFrameStarting() { m_previewController.layoutQuickPreview(); }

void BrowserPage::arrangingPopup() {
  m_operations.layoutDialog();
  m_aboutController.layoutDialog();
}

void BrowserPage::popupArranged(Renderer& renderer) { m_batchRename.syncTooltip(renderer); }

DialogDropdown& BrowserPage::dialogDropdown() { return m_dialogDropdown; }

ContextMenuControl* BrowserPage::contextMenu() { return m_menuController.menu(); }

luciole::WaylandTextClipboard& BrowserPage::clipboard() { return m_clipboard; }

luciole::WindowSurface& BrowserPage::surface() { return *m_surface; }

InputDispatcher& BrowserPage::dispatcher() { return *m_dispatcher; }

void BrowserPage::prepareOverlay() {
  m_renameController.cancelFileRename(false);
  m_sidebar.dismissDrawer();
  m_popup.close();
  cancelDrag();
  m_locationBar.clearCompletions();
  if (m_locationBar.editing()) {
    m_locationBar.endLocationEdit(false);
  }
}

Node& BrowserPage::sceneRoot() { return *m_root; }

bool BrowserPage::active() const { return m_active; }

bool BrowserPage::thumbnailsPaused() const { return m_thumbnails.clearing(); }

bool BrowserPage::hasOtherPane() const { return m_hasOther && m_hasOther(); }

void BrowserPage::setChooser(ChooserHooks hooks) {
  m_opener.setChoose(hooks.open);
  m_keyboard.setChooser(std::move(hooks));
  // A chooser returns files; it never launches them.
  m_browser.setFileActivatedCallback([](const luciole::Location&) {});
  m_miller.setFileActivatedCallback([](const luciole::Location&) {});
  m_pane.disableDrags();
  m_pane.focus();
}

void BrowserPage::requestWorkspace(
    WorkspaceCommand command, std::optional<luciole::Location> location, std::optional<luciole::ActionRequest> pending
) {
  if (!m_workspaceRequest) {
    return;
  }
  if (pending) {
    m_pendingWorkspaceRequest = std::move(pending);
  }
  m_workspaceRequest(command, std::move(location));
}

void BrowserPage::showContextMenu(
    std::vector<ContextMenuControlEntry> entries, std::function<void(int)> action, LayoutRect anchor
) {
  m_menuController.showContextMenu(std::move(entries), std::move(action), anchor);
}
