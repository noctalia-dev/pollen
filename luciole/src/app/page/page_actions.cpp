#include "app/page/page_actions.h"

#include "app/operation_hub.h"
#include "app/page/about_controller.h"
#include "app/page/application_chooser_controller.h"
#include "app/page/archive_controller.h"
#include "app/page/batch_rename_controller.h"
#include "app/page/create_controller.h"
#include "app/page/disk_usage_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/file_pane.h"
#include "app/page/folder_view_controller.h"
#include "app/page/location_bar_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/open_controller.h"
#include "app/page/operations_controller.h"
#include "app/page/page_context.h"
#include "app/page/page_settings.h"
#include "app/page/pattern_controller.h"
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
#include "app/page/transfer_controller.h"
#include "app/page/trash_controller.h"
#include "app/page/view_controller.h"
#include "browser/location_presentation.h"
#include "browser/miller_columns.h"
#include "browser/places.h"
#include "clipboard/text_clipboard.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "platform/terminal_launcher.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/virtual_grid_view.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

luciole::ActionContext PageActions::context() const {
  const auto& browser = m_page.browser();
  const auto& miller = m_services.miller;
  const auto& clipboard = m_page.clipboard();
  return {
      .model = browser.model(),
      .context = browser.contextSerial(),
      .query = browser.searchQuery(),
      .canBack = miller.enabled() ? miller.canBack() : m_services.browser.canBack(),
      .canForward =
          (miller.enabled() ? miller.canForward() : m_services.browser.canForward()) || m_features.archive.canReenter(),
      .canUp = browser.canUp(),
      .operationsBusy =
          m_page.jobs().busy() || m_features.transfers.pastePending() || m_features.transfers.extractionPending(),
      .pinsEditable = m_services.pins.editable(),
      .pinsBusy = m_services.pins.busy(),
      .canEmptyTrash = !m_page.jobs().busy(),
      .canEditRecent = !m_features.recent.busy(),
      .pinned = [this](const auto& location) { return m_services.pins.contains(location); },
      .viewMode = m_features.view.mode(),
      .showSidebar = m_features.sidebar.visible(),
      .showPreview = m_features.settings.previewEnabled(),
      .clipboardAvailable = clipboard.available(),
      .clipboardHasFiles = clipboard.hasFiles(),
      .clipboardHasImage = clipboard.hasImage(),
      .terminalAvailable = m_services.terminal.available(),
      .canUndo = m_services.hub.canUndo(),
      .canRedo = m_services.hub.canRedo(),
      .chooser = m_page.choosing(),
      .browseArchives = m_page.settings().browseArchives,
      .singleSelection = browser.model().singleSelection(),
      .folderViews = m_features.folderView.enabled(),
      .folderViewCustomized = m_features.folderView.customized()
  };
}

luciole::ActionContext PageActions::contextExcluding(const OperationJob* ignoreJob) const {
  auto result = context();
  if (ignoreJob != nullptr) {
    result.operationsBusy = m_services.hub.historyReplayBusy()
        || m_features.transfers.pastePending()
        || m_features.transfers.extractionPending()
        || m_page.jobs().newest([ignoreJob](const OperationJob& job) { return &job != ignoreJob && job.pending(); })
            != nullptr;
  }
  return result;
}

luciole::ActionRequest PageActions::request(bool withTargets) const {
  if (withTargets) {
    return luciole::ActionRegistry::capture(context());
  }
  const auto& browser = m_page.browser();
  return {browser.contextSerial(), browser.model().snapshot().location, browser.searchQuery(), {}};
}

luciole::ActionRequest PageActions::requestFor(const Entries& entries) const {
  auto result = request(false);
  for (const auto& entry : entries) {
    result.targets.push_back({entry.id, entry.location()});
  }
  return result;
}

luciole::ActionState PageActions::state(Action action, const luciole::ActionRequest& request) const {
  return luciole::ActionRegistry::state(action, context(), request);
}

bool PageActions::current(const luciole::ActionRequest& request, luciole::ActionScope scope) const {
  return luciole::ActionRegistry::current(context(), request, scope);
}

bool PageActions::targetsCurrent(const Entries& targets) const {
  const auto& model = m_page.browser().model();
  const bool current = std::ranges::all_of(targets, [&](const auto& target) {
    const auto* entry = model.entry(target.id);
    return entry != nullptr && entry->location() == target.location() && std::ranges::contains(model.rows(), target.id);
  });
  if (!current) {
    m_page.actionError(i18n::tr("view.menu.selection-changed"));
  }
  return current;
}

bool PageActions::canRenameInFolder(const OperationJob* ignoreJob) const {
  const auto& model = m_page.browser().model();
  return !m_page.choosing()
      && !contextExcluding(ignoreJob).operationsBusy
      && model.selectionAvailable()
      && model.snapshot().metadata.filesystem.readOnly != true;
}

bool PageActions::canRename(const luciole::DirectoryEntry& entry, const OperationJob* ignoreJob) const {
  return luciole::ActionRegistry::state(Action::Rename, contextExcluding(ignoreJob), requestFor({entry})).enabled;
}

void PageActions::dispatch(Action action) {
  dispatch(action, request(luciole::ActionRegistry::definition(action).scope == luciole::ActionScope::Targets));
}

bool PageActions::waitForDetails(Action action, const luciole::ActionRequest& request) {
  std::vector<luciole::EntryId> ids;
  ids.reserve(request.targets.size());
  for (const auto& target : request.targets) {
    ids.push_back(target.id);
  }
  const std::weak_ptr<int> lifetime = m_lifetime;
  const bool waiting = m_page.browser().whenMetadataReady(std::move(ids), [this, lifetime, action, request] {
    if (lifetime.expired()) {
      return;
    }
    if (action == Action::Rename && request.targets.size() == 1) {
      const auto& selected = m_page.browser().model().selection().selected;
      const auto* focused = m_page.dispatcher().focusedArea();
      auto* list = m_page.fileList();
      if (!m_page.active()
          || m_page.overlay()
          || m_page.popups().surface() != nullptr
          || selected.size() != 1
          || !selected.contains(request.targets.front().id)
          || m_features.locationBar.textFocused()
          || (list != nullptr && focused != nullptr && focused != list->focusArea())) {
        m_features.statusBar.clearMessage();
        return;
      }
    }
    dispatch(action, request);
  });
  if (waiting) {
    m_features.statusBar.setMessage(i18n::tr("common.reading-metadata"));
  }
  return waiting;
}

void PageActions::dispatch(Action action, const luciole::ActionRequest& request) {
  auto& miller = m_services.miller;
  // Location actions in Column view go to the deepest open folder, so that column takes the focus first.
  if (miller.enabled()
      && luciole::ActionRegistry::definition(action).scope == luciole::ActionScope::Location
      && miller.focused() + 1 < miller.columns().size()
      && current(request, luciole::ActionScope::Location)) {
    m_page.focusMiller(miller.columns().size() - 1);
    m_page.dispatcher().setFocus(m_page.fileList()->focusArea());
    dispatch(action, this->request(false));
    return;
  }
  if (luciole::ActionRegistry::definition(action).scope == luciole::ActionScope::Targets
      && current(request, luciole::ActionScope::Targets)
      && waitForDetails(action, request)) {
    return;
  }
  if (action == Action::Open) {
    action = luciole::ActionRegistry::openAction(context(), request);
    Logger("file-launch").debug("Open action dispatch ({} targets)", request.targets.size());
  }
  const auto allowed = state(action, request);
  if (!allowed.enabled) {
    m_page.actionError(i18n::tr(allowed.reasonKey));
    return;
  }
  m_features.statusBar.clearMessage();
  m_features.keys.clearTypeahead();
  if (!m_features.renamer.editingFile()) {
    m_features.renamer.cancelPendingResume();
  }
  const auto& definition = luciole::ActionRegistry::definition(action);
  const bool selectionAction = definition.scope == luciole::ActionScope::Selection;
  if (selectionAction) {
    if (miller.enabled()) {
      miller.interact(miller.focused());
    }
    m_page.dispatcher().cancelPointerCapture();
    m_page.fileList()->cancelPointerGesture();
  }
  Entries targets;
  // Recent items stand for files elsewhere; actions other than editing the list work on those files.
  const bool recentFiles = request.folder
      && request.folder->isRecent()
      && definition.scope == luciole::ActionScope::Targets
      && action != Action::RemoveFromRecent;
  for (const auto& target : request.targets) {
    if (const auto* entry = m_page.browser().model().entry(target.id)) {
      targets.push_back(recentFiles && entry->recentTarget() ? entry->atRecentTarget() : *entry);
    }
  }
  run({.action = action, .request = request, .targets = targets});
  if (!m_page.popups().surface() && selectionAction) {
    m_page.dispatcher().setFocus(m_page.fileList()->focusArea());
  }
  m_page.requestSync();
}

void PageActions::run(const Call& requested) {
  struct Handler {
    Action action;
    void (*run)(PageActions& self, const Call& call);
  };
  static constexpr auto files = [](PageActions& self, const Call& call) { self.copyFiles(call); };
  static constexpr auto paths = [](PageActions& self, const Call& call) { self.copyPaths(call); };
  static constexpr auto extract = [](PageActions& self, const Call& call) { self.extract(call); };
  static constexpr auto sort = [](PageActions& self, const Call& call) { self.m_features.view.sort(call.action); };
  static constexpr auto create = [](PageActions& self, const Call& call) {
    self.m_features.create.openCreateItem(
        *call.request.folder,
        call.action == Action::CreateFolder ? luciole::CreateKind::Folder : luciole::CreateKind::EmptyFile
    );
  };
  static constexpr auto submenu = [](PageActions& self, const Call& call) {
    self.m_features.submenus.open(luciole::ActionRegistry::menuId(call.action), false);
  };
  static constexpr auto openFolder = [](PageActions& self, const std::optional<luciole::Location>& target) {
    if (target) {
      self.m_page.browser().open(*target);
    }
  };
  static constexpr auto workspace = [](PageActions& self, WorkspaceCommand command) {
    self.m_page.requestWorkspace(command, std::nullopt, std::nullopt);
  };
  // clang-format off
  // One handler per action in enum order; the static_assert rejects a missing or misplaced row.
  static constexpr auto kHandlers = std::to_array<Handler>({
      {Action::Back, [](auto& self, const Call&) { self.navigateHistory(true); }},
      {Action::Forward, [](auto& self, const Call&) { self.navigateHistory(false); }},
      {Action::Up, [](auto& self, const Call&) { self.leaveFolder(); }},
      {Action::Home, [](auto& self, const Call&) { self.m_page.browser().home(); }},
      {Action::Root, [](auto& self, const Call&) { self.m_page.browser().open(luciole::Location::fromPath("/")); }},
      {Action::Refresh, [](auto& self, const Call&) {
         // Changes deep inside a folder leave no trace in the listing, so only this measures it again.
         self.m_page.browser().folderMeasures().remeasure();
         self.m_page.browser().refresh();
       }},
      {Action::Stop, [](auto& self, const Call&) { self.m_page.browser().stop(); }},
      {Action::EditLocation, [](auto& self, const Call&) { self.m_features.locationBar.beginLocationEdit(); }},
      {Action::Search, [](auto& self, const Call&) { self.m_features.locationBar.openFilter(); }},
      {Action::Grid, [](auto& self, const Call&) { self.m_features.view.choose(luciole::ViewMode::Grid); }},
      {Action::List, [](auto& self, const Call&) { self.m_features.view.choose(luciole::ViewMode::List); }},
      {Action::Miller, [](auto& self, const Call&) { self.m_features.view.choose(luciole::ViewMode::Miller); }},
      {Action::ShowHidden, [](auto& self, const Call&) { self.m_features.view.toggleHidden(); }},
      {Action::ShowSidebar, [](auto& self, const Call&) { self.m_features.sidebar.toggle(); }},
      {Action::ShowPreview, [](auto& self, const Call&) { self.m_features.settings.togglePreview(); }},
      {Action::QuickPreview, [](auto& self, const Call&) { self.m_features.preview.showQuickPreview(); }},
      {Action::OpenWith, [](auto& self, const Call& call) { self.m_features.applicationChooser.show(call.targets); }},
      {Action::SortName, sort},
#define X(Kind, field, name, label, glyph, defaultWidth, shown) {Action::Sort##Kind, sort},
      LUCIOLE_DETAILS_COLUMNS(X)
#undef X
      {Action::Ascending, sort},
      {Action::Descending, sort},
      {Action::FoldersFirst, sort},
      {Action::HiddenLast, sort},
      {Action::GroupNone, sort},
      {Action::GroupType, sort},
      {Action::GroupModified, sort},
      {Action::ResetFolderView, [](auto& self, const Call& call) { self.m_features.folderView.reset(*call.request.folder); }},
      {Action::Open, [](auto& self, const Call& call) {
         if (self.m_features.opener.open(call.targets)) {
           self.m_features.pane.focusNextFrame();
         }
       }},
      {Action::ContainingFolder, [](auto& self, const Call& call) {
         self.m_page.reveals().showContaining(call.targets.front().location());
       }},
      {Action::OriginalLocation, [](auto& self, const Call& call) {
         self.m_page.reveals().showContaining(*call.targets.front().trashInfo().original);
       }},
      {Action::ShowLinkTarget, [](auto& self, const Call& call) {
         self.m_page.reveals().showLinkTarget(call.targets.front().location());
       }},
      {Action::Pin, [](auto& self, const Call& call) { self.pin(call.targets); }},
      {Action::Unpin, [](auto& self, const Call& call) { self.unpin(call.targets); }},
      {Action::CutFiles, files},
      {Action::CopyFiles, files},
      {Action::PasteFiles, [](auto& self, const Call& call) { self.m_features.transfers.paste(call.request); }},
      {Action::Rename, [](auto& self, const Call& call) {
         if (call.targets.size() == 1) {
           self.m_features.renamer.openFileRename(call.targets.front());
         } else {
           self.m_features.batchRename.open(call.targets);
         }
       }},
      {Action::CreateLink, [](auto& self, const Call& call) { self.m_features.create.openLinkDialog(call.targets.front()); }},
      {Action::Trash, [](auto& self, const Call& call) { self.m_features.trash.trashItems(call.targets); }},
      {Action::Restore, [](auto& self, const Call& call) { self.m_features.trash.restore(call.targets); }},
      {Action::DeletePermanently, [](auto& self, const Call& call) { self.m_features.trash.deleteItems(call.targets); }},
      {Action::Properties, [](auto& self, const Call& call) { self.m_features.properties.show(call.targets); }},
      {Action::Compress, [](auto& self, const Call& call) { self.m_features.archive.compress(call.targets); }},
      {Action::ExtractHere, extract},
      {Action::ExtractTo, extract},
      {Action::BrowseArchive, [](auto& self, const Call& call) { self.m_features.archive.browse(call.targets.front().location()); }},
      {Action::CreateFolder, create},
      {Action::CreateFile, create},
      {Action::NewDocument, submenu},
      {Action::PinCurrent, [](auto& self, const Call& call) {
         const auto& folder = *call.request.folder;
         self.m_features.sidebar.pinFolders(
             {{luciole::locationBreadcrumbs(folder).back().label, folder, {}}}, self.m_services.pins.bookmarks().size()
         );
       }},
      {Action::UnpinCurrent, [](auto& self, const Call& call) { self.m_services.pins.remove(*call.request.folder); }},
      {Action::ReloadPins, [](auto& self, const Call&) { self.m_services.pins.reload(); }},
      {Action::EmptyTrash, [](auto& self, const Call&) { self.m_features.trash.openEmptyTrash(); }},
      {Action::RemoveFromRecent, [](auto& self, const Call& call) { self.m_features.recent.remove(call.targets); }},
      {Action::ClearRecent, [](auto& self, const Call&) { self.m_features.recent.openClear(); }},
      {Action::SelectAll, [](auto& self, const Call&) { self.m_page.browser().model().selectAll(); }},
      {Action::InvertSelection, [](auto& self, const Call&) { (void)self.m_page.browser().model().invertSelection(); }},
      {Action::SelectPattern, [](auto& self, const Call& call) { self.m_features.pattern.open(call.request); }},
      {Action::ClearSelection, [](auto& self, const Call&) {
         self.m_page.fileList()->cancelPointerGesture();
         self.m_page.browser().model().clearSelection();
       }},
      {Action::Settings, [](auto& self, const Call&) { self.m_features.settingsDialog.toggle(); }},
      {Action::About, [](auto& self, const Call&) { self.m_features.about.open(); }},
      {Action::MenuBack, [](auto& self, const Call&) { self.m_features.menus.openMenu(); }},
      {Action::SortMenu, [](auto& self, const Call&) { self.m_features.menus.openSortMenu(); }},
      {Action::GroupMenu, [](auto& self, const Call&) { self.m_features.menus.openGroupMenu(); }},
      {Action::SelectionMenu, [](auto& self, const Call&) { self.m_features.menus.openSelectionMenu(); }},
      {Action::CopyPath, paths},
      {Action::CopyUri, paths},
      {Action::Terminal, [](auto& self, const Call& call) { self.openTerminal(*call.request.folder); }},
      {Action::CopyTargetPath, paths},
      {Action::CopyTargetUri, paths},
      {Action::RunProgram, [](auto& self, const Call& call) { self.m_features.programs.run(call.request, false); }},
      {Action::RunInTerminal, [](auto& self, const Call& call) { self.m_features.programs.run(call.request, true); }},
      {Action::Scripts, submenu},
      {Action::Undo, [](auto& self, const Call&) { (void)self.m_services.hub.replayHistory(self.m_id, false); }},
      {Action::Redo, [](auto& self, const Call&) { (void)self.m_services.hub.replayHistory(self.m_id, true); }},
      {Action::Operations, [](auto& self, const Call&) { self.m_features.operations.open(); }},
      {Action::TargetTerminal, [](auto& self, const Call& call) { self.openTerminal(call.targets.front().location()); }},
      {Action::OpenAdmin, [](auto& self, const Call& call) {
         openFolder(self, call.targets.front().location().administratorLocation());
       }},
      {Action::OpenCurrentAdmin, [](auto& self, const Call& call) {
         openFolder(self, call.request.folder->administratorLocation());
       }},
      {Action::LeaveAdmin, [](auto& self, const Call& call) {
         openFolder(self, call.request.folder->unprivilegedLocation());
       }},
      {Action::DiskUsage, [](auto& self, const Call& call) { self.m_features.diskUsage.open(*call.request.folder); }},
      {Action::NewTab, [](auto& self, const Call&) { workspace(self, WorkspaceCommand::NewTab); }},
      {Action::NewWindow, [](auto& self, const Call&) { workspace(self, WorkspaceCommand::NewWindow); }},
      {Action::SplitView, [](auto& self, const Call&) { workspace(self, WorkspaceCommand::Split); }},
      {Action::CloseWindow, [](auto& self, const Call&) { workspace(self, WorkspaceCommand::CloseWindow); }},
      {Action::ClosePane, [](auto& self, const Call&) { workspace(self, WorkspaceCommand::ClosePane); }},
      {Action::KeyboardShortcuts, [](auto& self, const Call&) { self.m_features.shortcuts.open(); }},
  });
  // clang-format on
  static_assert(luciole::actionTableInOrder(kHandlers));
  kHandlers[std::to_underlying(requested.action)].run(*this, requested);
}

void PageActions::navigateHistory(bool back) {
  if (!back && m_features.archive.canReenter()) {
    m_features.archive.reenter();
    return;
  }
  auto& miller = m_services.miller;
  if (!miller.enabled()) {
    (void)(back ? m_services.browser.back() : m_services.browser.forward());
    return;
  }
  m_features.renamer.commitOrCancelInline();
  if (back ? miller.back() : miller.forward()) {
    m_page.millerView().revealFocused();
  }
}

void PageActions::leaveFolder() {
  auto& miller = m_services.miller;
  if (miller.enabled() && miller.focused() > 0) {
    m_page.focusMiller(miller.focused() - 1);
    m_page.dispatcher().setFocus(m_page.fileList()->focusArea());
    return;
  }
  if (miller.up()) {
    m_features.renamer.commitOrCancelInline();
    m_features.pane.focusNextFrame();
    return;
  }
  if (auto current = m_page.browser().model().snapshot().location; m_page.browser().up()) {
    m_page.reveals().onReload({std::move(*current)});
    m_page.focusFileList();
  }
}

void PageActions::extract(const Call& call) {
  std::vector<luciole::Location> sources;
  sources.reserve(call.targets.size());
  for (const auto& target : call.targets) {
    sources.push_back(target.location());
  }
  if (call.action == Action::ExtractHere) {
    m_features.archive.extractHere(std::move(sources));
  } else {
    m_features.archive.extractTo(std::move(sources));
  }
}

void PageActions::copyFiles(const Call& call) {
  luciole::FilePayload payload{.locations = {}, .cut = call.action == Action::CutFiles};
  for (const auto& target : call.targets) {
    payload.locations.push_back(target.location());
  }
  if (!m_page.clipboard().setFiles(std::move(payload))) {
    m_page.actionError(i18n::tr("view.error.copy-failed"));
  }
}

void PageActions::copyPaths(const Call& call) {
  std::string text;
  const bool uri = call.action == Action::CopyUri || call.action == Action::CopyTargetUri;
  const auto append = [&](const luciole::Location& location) {
    if (!text.empty()) {
      text += '\n';
    }
    text += uri ? location.uri() : luciole::locationEditText(location);
  };
  if (call.action == Action::CopyPath || call.action == Action::CopyUri) {
    append(*call.request.folder);
  } else {
    for (const auto& target : call.targets) {
      append(target.location());
    }
  }
  if (text.size() > 1024 * 1024) {
    m_page.actionError(i18n::tr("view.error.clipboard-limit"));
  } else {
    m_page.clipboard().setClipboardText(std::move(text));
  }
}

void PageActions::openTerminal(const luciole::Location& target) {
  const auto context = m_page.browser().contextSerial();
  const std::weak_ptr<int> lifetime = m_lifetime;
  m_services.terminal.open(target, [this, lifetime, context](std::string error) {
    if (!lifetime.expired() && context == m_page.browser().contextSerial() && !error.empty()) {
      m_page.actionError(std::move(error));
    }
  });
}

void PageActions::pin(const Entries& targets) {
  std::vector<luciole::Bookmark> pins;
  for (const auto& target : targets) {
    if (auto location = target.location(); !m_services.pins.contains(location)) {
      pins.push_back({target.displayName(), std::move(location), {}});
    }
  }
  m_features.sidebar.pinFolders(std::move(pins), m_services.pins.bookmarks().size());
}

void PageActions::unpin(const Entries& targets) {
  std::vector<luciole::Location> locations;
  locations.reserve(targets.size());
  for (const auto& target : targets) {
    locations.push_back(target.location());
  }
  m_services.pins.removeMany(locations);
}
