#pragma once

#include "app/operation_hub.h"
#include "app/page/about_controller.h"
#include "app/page/application_chooser_controller.h"
#include "app/page/archive_controller.h"
#include "app/page/batch_rename_controller.h"
#include "app/page/create_controller.h"
#include "app/page/details_header_controller.h"
#include "app/page/dialog_dropdown.h"
#include "app/page/disk_usage_controller.h"
#include "app/page/drag_drop_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/file_pane.h"
#include "app/page/folder_icon_controller.h"
#include "app/page/folder_updates.h"
#include "app/page/folder_view_controller.h"
#include "app/page/location_bar_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/mount_controller.h"
#include "app/page/open_controller.h"
#include "app/page/operations_controller.h"
#include "app/page/page_actions.h"
#include "app/page/page_context.h"
#include "app/page/page_keyboard.h"
#include "app/page/page_pointer.h"
#include "app/page/page_popup.h"
#include "app/page/page_settings.h"
#include "app/page/pattern_controller.h"
#include "app/page/place_edit_controller.h"
#include "app/page/preview_controller.h"
#include "app/page/program_controller.h"
#include "app/page/properties_controller.h"
#include "app/page/recent_controller.h"
#include "app/page/rename_controller.h"
#include "app/page/reveal_controller.h"
#include "app/page/settings_controller.h"
#include "app/page/shortcuts_controller.h"
#include "app/page/sidebar_controller.h"
#include "app/page/status_bar_controller.h"
#include "app/page/submenu_controller.h"
#include "app/page/text_menu_controller.h"
#include "app/page/toolbar_controller.h"
#include "app/page/transfer_controller.h"
#include "app/page/trash_controller.h"
#include "app/page/view_controller.h"
#include "app/page/zoom_controller.h"
#include "app/workspace_command.h"
#include "browser/action_registry.h"
#include "browser/browser_controller.h"
#include "browser/folder_views.h"
#include "browser/path_completion.h"
#include "browser/tab_workspace.h"
#include "clipboard/text_clipboard.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "operations/template_catalog.h"
#include "platform/desktop_integration.h"
#include "platform/file_launcher.h"
#include "platform/terminal_launcher.h"
#include "render/animation/animation_manager.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "thumbnails/preview_service.h"
#include "ui/browser/file_icon.h"
#include "ui/browser/file_tooltip.h"
#include "ui/browser/file_view.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/input.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/tooltip_presenter.h"
#include "wayland/text_input_service.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"
#include "xdg-shell-client-protocol.h"

#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <utility>

class BrowserPage final : public PageContext, public OperationHub::Owner, private PagePopupHost {
public:
  using Action = luciole::BrowserAction;

  // `id` is the page's TabId in the workspace; the page shows the jobs `hub` routes to it. `dispatcher` is the input
  // dispatcher of the window that owns `surface`.
  BrowserPage(
      WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput,
      const luciole::BrowserSettings& settings, luciole::WaylandTextClipboard& clipboard,
      luciole::WindowSurface& surface, InputDispatcher& dispatcher, AnimationManager& animations,
      luciole::PinService& pins, luciole::DriveMonitor& drives, luciole::FileIconCache& icons,
      luciole::ThumbnailService& thumbnails, luciole::ViewPreferenceWriter& preferences,
      luciole::FolderViewService* folderViews, luciole::RecentFiles& recentFiles, OperationHub& hub, luciole::TabId id
  );

  luciole::BrowserController& browser() override;
  const luciole::BrowserController& browser() const;
  luciole::BrowserController& locationBrowser() override;
  const luciole::BrowserController& locationBrowser() const;
  void focusMiller(std::size_t index, bool reveal = true) override { m_pane.focusColumn(index, reveal); }
  // Makes this a file picker page. Call it before the scene is built.
  void setChooser(ChooserHooks hooks);
  // Adds files a file picker returned to the shared recent list, as GTK's picker does.
  void rememberChosen(const std::vector<luciole::Location>& files);
  // Filters the page's browser and every Miller column; new columns copy their parent's filter.
  void setEntryFilter(const luciole::DirectoryModel::EntryFilter& filter);
  bool choosing() const override { return m_keyboard.choosing(); }

  ~BrowserPage();

  void iconThemeChanged();
  // The system font changed: rebuild the file views and lay out the window and its popup again.
  void fontChanged();

  void openLaunchLocation(const luciole::Location& location);

  // True while page-local work that outlives the window runs: launching, saving places or preferences, a paste.
  bool busy() const;
  void shutdown();
  // OperationHub::Owner: hands the job to the controller of its kind.
  void jobChanged(OperationJob& job) override;
  void activityChanged() override { m_operations.markDirty(); }
  void setOperationRequest(std::function<void(luciole::JobId, bool)> callback) {
    m_operationRequest = std::move(callback);
  }
  void reviewOperation(luciole::JobId id, bool retry);
  void transfersFinished(const std::vector<luciole::TransferResult>& results) override;
  void
  locationsChanged(std::span<const luciole::Location> locations, bool metadataOnly, bool includeMonitored) override;
  void aliasesChanged(
      std::span<const luciole::Location> originalLocations, std::span<const luciole::NativeMutationAlias> aliases,
      bool metadataOnly, bool includeMonitored
  ) override;
  bool wantsNativeAliases() const override;
  void leaveDrive(const luciole::Location& root) override;
  bool driveReadersBusy(const luciole::Location& root) const override;
  // The shared thumbnail service changed.
  void thumbnailsChanged();

  luciole::BrowserSettings options() const;
  std::optional<luciole::Location> location() const;
  const std::optional<luciole::Location>& sessionLocation() const;
  void setLocationChangedCallback(std::function<void()> callback, std::optional<luciole::Location> requested);
  std::string title() const;
  std::optional<luciole::FileTooltipTarget> fileTooltipAt(float x, float y) const;
  void preferencesChanged(const std::string& error);
  // Per-folder views were loaded, switched on or off, or changed in any page: apply the current folder's again.
  void folderViewsChanged() { m_folderView.apply(); }
  void placesChanged();
  void drivesChanged();
  void driveUsageChanged();
  void clipboardChanged();
  void clearExternalDrop();
  const std::vector<luciole::Bookmark>* draggedFolders() const;
  luciole::FileDropTarget externalDrop(float x, float y, const std::vector<luciole::Bookmark>* pins);
  luciole::FileDropTarget externalDestination(const luciole::Location& destination, LayoutRect rect);
  void iconsReady();
  void reusePlacesFrom(BrowserPage& previous);
  void workspaceError(const std::string& message);
  bool owns(const Node* node) const;
  // The window dispatcher's focus moved to `focused`.
  void focusChanged(InputArea* focused);
  void syncSearchOrder();
  void windowFocusChanged(bool entered);
  void windowVisibilityChanged(bool visible);
  bool completeLocationOnTab(std::uint32_t modifiers);
  bool locationSuggestionsContain(float x, float y) const;
  bool inlineRenameTab(bool reverse);
  void commitInlineRename();
  bool sidebarKey(const KeyboardEvent& event);
  bool sidebarOverlays(float x, float y) const;
  void prepareSidebar(float width);
  void arrangeSidebar(Renderer& renderer, float top, float height);
  void stampFocusKeys(Node& node);
  void duplicateFrom(BrowserPage& source);
  void open(const luciole::Location& location);
  void setWorkspaceRequest(std::function<void(WorkspaceCommand, std::optional<luciole::Location>)> callback);
  void configurationChanged();
  void setHasOther(std::function<bool()> callback);
  void setForeignDrop(std::function<std::optional<std::pair<luciole::Location, LayoutRect>>(float, float)> callback);
  bool popupOwns(wl_surface* surface) const;
  bool popupCapturesAllKeys() const;
  bool popup() const;
  bool dimsWindow() const;
  bool overlay() const override;
  // Mouse Back/Forward while an overlay covers the page: Disk Usage walks its own folder history.
  void overlayNavigate(bool back);
  bool previewVisible() const;
  int previewWidth() const;
  float previewAreaWidth() const;
  void savePreviewWidth(int width);
  void setPreviewBounds(std::optional<LayoutRect> bounds);
  void layoutNavigation(Renderer& renderer);
  bool dragging() const;
  bool contains(float x, float y) const;
  luciole::WindowSurface* boundSurface() const;
  // Moves the page to another window: its surface and that window's input dispatcher.
  void rebind(luciole::WindowSurface& surface, InputDispatcher& dispatcher);
  // `roundCorner`: this pane starts the content plane beside the sidebar and rounds its top-left corner.
  void prepare(LayoutRect bounds, bool active, bool roundCorner, bool showTabs = false);
  LayoutRect paneTabBounds() const;
  void deactivate();
  void hide();
  void mount(Node& host);
  void unmount();
  Node* root() const;
  std::unique_ptr<Node> takeToolbar();
  void returnToolbar(std::unique_ptr<Node> node);
  void takeSidebar(Node& host);
  void returnSidebar();
  Node* sidebar() const;
  void ensureScene();

  float sidebarWidth() const;
  float sidebarControlWidth() const;
  void pumpJobs();
  void workspaceMenu(std::vector<ContextMenuControlEntry> entries, std::function<void(int)> callback, float x, float y);
  void transferTo(const luciole::Location& destination, bool copy);
  std::optional<std::pair<luciole::Location, LayoutRect>> foreignTarget(float x, float y) const;

  void outputChanged(wl_output* output);

  void pointer(const PointerEvent& event);

  void keyboard(const KeyboardEvent& event);
  PagePopup& popups() override;
  RevealController& reveals() override;

private:
  luciole::ActionRequest actionRequest(bool withTargets) const override { return m_actions.request(withTargets); }
  luciole::ActionRequest requestFor(const std::vector<luciole::DirectoryEntry>& entries) const override {
    return m_actions.requestFor(entries);
  }
  void openDiskUsage(const luciole::Location& location) override;
  luciole::ActionState actionState(Action action, const luciole::ActionRequest& request) const override {
    return m_actions.state(action, request);
  }
  void dispatchAction(Action action) override { m_actions.dispatch(action); }
  void dispatchAction(Action action, const luciole::ActionRequest& request) override {
    m_actions.dispatch(action, request);
  }

  void actionError(std::string message) override;
  void setActionMessage(std::string message) override;
  void restorePlaceFocus(luciole::Location location) override;

  bool targetsCurrent(const std::vector<luciole::DirectoryEntry>& targets) override {
    return m_actions.targetsCurrent(targets);
  }
  bool requestCurrent(const luciole::ActionRequest& request, luciole::ActionScope scope) const override {
    return m_actions.current(request, scope);
  }
  bool operationsBusy() const override { return m_actions.operationsBusy(); }
  std::vector<std::string> runningJobTitles() const override;
  PageJobs& jobs() override;
  bool visible() const override;
  bool active() const override;
  bool thumbnailsPaused() const override;
  void prepareOverlay() override;
  Node& sceneRoot() override;
  ToolbarController& toolbar() override;
  const luciole::BrowserSettings& settings() const override { return m_settings.value(); }
  bool hasOtherPane() const override;
  void requestWorkspace(
      WorkspaceCommand command, std::optional<luciole::Location> location, std::optional<luciole::ActionRequest> pending
  ) override;
  void requestSync() override;
  float pointerX() const override;
  float pointerY() const override;
  VirtualGridView* fileList() override { return m_pane.list(); }
  Flex& filePane() override { return m_pane.root(); }
  MillerView& millerView() override { return m_pane.columns(); }
  ViewController& view() override;
  float gridIconSize() const override;
  float rowIconSize() const override;
  void setRenamingEntry(std::optional<luciole::EntryId> entry, bool cancelGesture = false) override;
  std::optional<LayoutRect> entryNameRect(luciole::EntryId id, float singleLineHeight) const override {
    return m_pane.entryNameRect(id, singleLineHeight);
  }
  void ensureNameColumnVisible() override;
  bool canInlineRenameInCurrentFolder(const OperationJob* ignoreJob) const override {
    return m_actions.canRenameInFolder(ignoreJob);
  }
  bool canInlineRename(const luciole::DirectoryEntry& entry, const OperationJob* ignoreJob) const override {
    return m_actions.canRename(entry, ignoreJob);
  }
  void refreshAfterRename(
      const luciole::Location& source, std::optional<luciole::Location> revealDestination = std::nullopt
  ) override;
  void notifyTextInputChanged(TextInputClient& client) override;

  void operationProgressTick();

  void applySettings(const luciole::BrowserSettings& settings, bool force) override;
  void setSearchRecursive(bool recursive) override;

  void cancelDrag() override;

  // Frame: prepareFrame() syncs the page and its controllers, then layoutFrame() lays them out.
  void syncBrowser();
  void prepareFrame(bool, bool layout);
  void layoutFrame(Renderer& renderer);

  // Scene.
  void buildScene();

  luciole::WindowSurface& popupParent() override;
  InputDispatcher& popupParentDispatcher() override;
  void popupOpening(ContextMenuControl* menu) override;
  void popupClosing() override;
  void popupReleased() override;
  void popupFocusChanged(InputArea* focused) override;
  DialogWidth dialogTier(DialogWidth tier) const override;
  void measuringDialog(float width, bool widthChanged) override;
  void popupFrameStarting() override;
  void arrangingPopup() override;
  void popupArranged(Renderer& renderer) override;

  void showContextMenu(
      std::vector<ContextMenuControlEntry> entries, std::function<void(int)> action, LayoutRect anchor
  ) override;
  DialogDropdown& dialogDropdown() override;
  ContextMenuControl* contextMenu() override;
  luciole::WaylandTextClipboard& clipboard() override;
  luciole::WindowSurface& surface() override;
  InputDispatcher& dispatcher() override;
  void focusFileList() override { m_pane.focus(); }
  void reportLocation();

  WaylandConnection& m_connection;
  RenderContext& m_renderer;
  TextInputService& m_textInput;
  AnimationManager& m_animations;
  luciole::WindowSurface* m_surface;
  InputDispatcher* m_dispatcher;
  luciole::BrowserController m_browser;
  luciole::MillerColumns m_miller;
  std::optional<luciole::Location> m_reportedLocation;
  bool m_launchPending = false;
  std::function<void()> m_locationChanged;
  // The focused view's folder and model; a folder change within the same view resets the file view.
  std::optional<luciole::Location> m_viewLocation;
  const luciole::DirectoryModel* m_viewModel = nullptr;
  luciole::FileIconCache& m_icons;
  luciole::ThumbnailService& m_thumbnails;
  luciole::PreviewService m_preview{m_thumbnails};
  std::optional<luciole::Location> m_retiringPreview;
  bool m_thumbnailClearing = false;
  std::string m_thumbnailError;
  luciole::FileViewAdapter m_listAdapter;
  luciole::FileViewAdapter m_gridAdapter;
  luciole::ViewPreferenceWriter& m_preferences;
  luciole::PinService& m_pins;
  luciole::FolderViewService* m_folderViews; // nullptr in file pickers, which keep their own sort and view mode.
  luciole::DriveMonitor& m_drives;
  luciole::FileLauncher m_launcher;
  OperationHub& m_hub;
  PageJobs m_jobs;
  DialogDropdown m_dialogDropdown{*this, m_connection, m_renderer};
  TrashController m_trashController{*this};
  RecentController m_recentController;
  FolderViewController m_folderView{*this, m_folderViews, m_browser, m_miller};
  RenameController m_renameController{*this};
  FolderIconController m_folderIconController{*this, m_icons};
  PropertiesController m_propertiesController{
      *this, m_icons, [this](const luciole::Location& folder, std::function<void()> onCancel) {
        m_folderIconController.open(folder, std::move(onCancel));
      }
  };
  BatchRenameController m_batchRename{*this};
  luciole::TemplateCatalog m_templates;
  SubmenuController m_submenus{*this, m_connection, m_renderer, m_animations};
  TextMenuController m_textMenu{*this, m_connection, m_renderer, m_animations};
  ProgramController m_programs{*this, m_submenus, m_connection};
  CreateController m_createController{*this, m_templates, m_submenus};
  MountController m_mountController{*this};
  DiskUsageController m_diskUsageController{*this, m_icons, m_trashController};
  TransferController m_transferController{*this, [this] { operationProgressTick(); }, m_createController};
  OperationsController m_operations{*this, m_hub, [this](luciole::JobId id, bool retry) {
                                      if (m_operationRequest) {
                                        m_operationRequest(id, retry);
                                      }
                                    }};
  MenuController m_menuController{
      *this,      m_pins,          m_transferController, m_terminal, m_siblingCompletion, m_createController,
      m_submenus, m_detailsHeader, m_locationBar,        m_programs
  };
  PlaceEditController m_placeEditor{*this, m_pins, m_preferences, m_menuController, m_propertiesController};
  SettingsController m_settingsController{*this, m_preferences, m_thumbnails, [this] { m_thumbnails.clearCache(); }};
  AboutController m_aboutController{*this, m_launcher};
  ShortcutsController m_shortcutsController{*this};
  ApplicationChooserController m_applicationChooser{*this, m_launcher, m_icons};
  PreviewController m_previewController{*this, m_preview, m_thumbnails, m_icons, m_renderer, m_applicationChooser};
  DetailsHeaderController m_detailsHeader{*this, m_preferences, m_listAdapter, m_gridAdapter, m_menuController};
  LocationBarController m_locationBar{*this, m_connection, m_fileKeys, m_menuController};
  SidebarController m_sidebar{*this,        m_pins,           m_drives,      m_preferences,
                              m_animations, m_menuController, m_placeEditor, m_propertiesController,
                              m_dragDrop};
  DragDropController m_dragDrop{*this,   m_connection, m_pins,    m_transferController, m_thumbnails,
                                m_icons, m_miller,     m_sidebar, m_locationBar};
  ArchiveController m_archiveController{*this, m_launcher, m_icons, m_connection, m_dragDrop, m_preferences};
  FileKeyboardController m_fileKeys{*this, m_textInput, m_miller, m_menuController, m_locationBar, m_statusBar};
  StatusBarController m_statusBar{*this, m_animations, m_pins, m_settingsController, m_fileKeys};
  ZoomController m_zoom{*this, m_preferences, m_listAdapter, m_gridAdapter};
  ToolbarController m_toolbar{*this, m_sidebar, m_locationBar, m_operations, m_menuController, m_preferences};
  PatternController m_pattern{*this};
  RevealController m_reveal{*this};
  OpenController m_opener{*this, m_launcher, m_miller, m_programs, m_recentController};
  FolderUpdates m_updates{*this, m_browser, m_miller, m_sidebar, m_dragDrop, m_renameController};
  ViewController m_view{*this,        m_browser, m_miller,        m_preferences,      m_listAdapter, m_gridAdapter,
                        m_folderView, m_zoom,    m_detailsHeader, m_renameController, m_fileKeys,    m_locationBar};
  luciole::WaylandTextClipboard& m_clipboard;
  luciole::TerminalLauncher m_terminal;
  luciole::PathCompletion m_siblingCompletion;
  Node* m_root = nullptr;
  std::unique_ptr<Node> m_detachedRoot;
  Flex* m_body = nullptr;
  Flex* m_paneHeader = nullptr;
  Label* m_paneTitle = nullptr;
  LayoutRect m_pageBounds{};
  std::optional<InputDispatcher::TabFocusSnapshot> m_stashedFocus;
  std::optional<luciole::BrowseViewport> m_inactiveViewport;
  std::function<void(WorkspaceCommand, std::optional<luciole::Location>)> m_workspaceRequest;
  bool m_visible = false, m_active = false;
  luciole::TabId m_workspaceId;
  std::uint64_t m_nextFocusKey = 0;
  std::function<bool()> m_hasOther;
  std::optional<luciole::ActionRequest> m_pendingWorkspaceRequest;
  std::function<void(luciole::JobId, bool)> m_operationRequest;
  std::optional<std::pair<luciole::JobId, bool>> m_pendingOperation;
  Flex* m_paneContentFrame = nullptr;
  Button* m_closePaneButton = nullptr;
  bool m_browserDirty = true;
  PagePopup m_popup{*this, m_connection, m_renderer, m_textInput, m_animations};
  PagePointer m_pointer{
      *this,
      m_connection,
      m_miller,
      {.batchRename = m_batchRename,
       .header = m_detailsHeader,
       .dropdown = m_dialogDropdown,
       .drags = m_dragDrop,
       .keys = m_fileKeys,
       .locationBar = m_locationBar,
       .menus = m_menuController,
       .renamer = m_renameController,
       .sidebar = m_sidebar,
       .statusBar = m_statusBar,
       .submenus = m_submenus,
       .textMenu = m_textMenu,
       .zoom = m_zoom}
  };
  FilePane m_pane{
      *this,
      m_connection,
      m_browser,
      m_miller,
      {.list = m_listAdapter, .grid = m_gridAdapter},
      m_icons,
      m_thumbnails,
      m_preferences,
      {.header = m_detailsHeader,
       .drags = m_dragDrop,
       .keys = m_fileKeys,
       .menus = m_menuController,
       .renamer = m_renameController,
       .statusBar = m_statusBar,
       .view = m_view,
       .zoom = m_zoom}
  };
  PageSettings m_settings;
  PageActions m_actions{
      *this,
      m_workspaceId,
      {.browser = m_browser, .miller = m_miller, .hub = m_hub, .pins = m_pins, .terminal = m_terminal},
      {.about = m_aboutController,
       .applicationChooser = m_applicationChooser,
       .archive = m_archiveController,
       .batchRename = m_batchRename,
       .create = m_createController,
       .diskUsage = m_diskUsageController,
       .folderView = m_folderView,
       .keys = m_fileKeys,
       .locationBar = m_locationBar,
       .menus = m_menuController,
       .opener = m_opener,
       .operations = m_operations,
       .pane = m_pane,
       .pattern = m_pattern,
       .preview = m_previewController,
       .programs = m_programs,
       .properties = m_propertiesController,
       .recent = m_recentController,
       .renamer = m_renameController,
       .settings = m_settings,
       .settingsDialog = m_settingsController,
       .shortcuts = m_shortcutsController,
       .sidebar = m_sidebar,
       .statusBar = m_statusBar,
       .submenus = m_submenus,
       .transfers = m_transferController,
       .trash = m_trashController,
       .view = m_view}
  };
  PageKeyboard m_keyboard{
      *this,
      m_connection,
      m_miller,
      {.archive = m_archiveController,
       .dropdown = m_dialogDropdown,
       .diskUsage = m_diskUsageController,
       .drags = m_dragDrop,
       .folderIcon = m_folderIconController,
       .header = m_detailsHeader,
       .keys = m_fileKeys,
       .locationBar = m_locationBar,
       .menus = m_menuController,
       .pane = m_pane,
       .pointer = m_pointer,
       .preview = m_previewController,
       .properties = m_propertiesController,
       .renamer = m_renameController,
       .settings = m_settingsController,
       .shortcuts = m_shortcutsController,
       .sidebar = m_sidebar,
       .textMenu = m_textMenu,
       .trash = m_trashController,
       .zoom = m_zoom}
  };
};
