#pragma once

#include "browser/action_registry.h"
#include "browser/tab_workspace.h"
#include "fs/directory_entries.h"

#include <memory>
#include <vector>

class AboutController;
class ApplicationChooserController;
class ArchiveController;
class BatchRenameController;
class CreateController;
class DiskUsageController;
class FileKeyboardController;
class FilePane;
class FolderViewController;
class LocationBarController;
class MenuController;
class OpenController;
class OperationHub;
class OperationJob;
class OperationsController;
class PageContext;
class PageSettings;
class PatternController;
class PreviewController;
class ProgramController;
class PropertiesController;
class RecentController;
class RenameController;
class SettingsController;
class ShortcutsController;
class SidebarController;
class StatusBarController;
class SubmenuController;
class TransferController;
class TrashController;
class ViewController;
namespace luciole {
  class BrowserController;
  class MillerColumns;
  class PinService;
  class TerminalLauncher;
} // namespace luciole

// The page's actions: which ones its folder, selection and running jobs allow, and handing an action to the feature
// that does it. Menus, shortcuts and buttons all come through here.
class PageActions {
public:
  using Action = luciole::BrowserAction;
  using Entries = std::vector<luciole::DirectoryEntry>;

  struct Services {
    luciole::BrowserController& browser;
    luciole::MillerColumns& miller;
    OperationHub& hub;
    luciole::PinService& pins;
    luciole::TerminalLauncher& terminal;
  };
  // The features that do the work. The page owns them.
  struct Features {
    AboutController& about;
    ApplicationChooserController& applicationChooser;
    ArchiveController& archive;
    BatchRenameController& batchRename;
    CreateController& create;
    DiskUsageController& diskUsage;
    FolderViewController& folderView;
    FileKeyboardController& keys;
    LocationBarController& locationBar;
    MenuController& menus;
    OpenController& opener;
    OperationsController& operations;
    FilePane& pane;
    PatternController& pattern;
    PreviewController& preview;
    ProgramController& programs;
    PropertiesController& properties;
    RecentController& recent;
    RenameController& renamer;
    PageSettings& settings;
    SettingsController& settingsDialog;
    ShortcutsController& shortcuts;
    SidebarController& sidebar;
    StatusBarController& statusBar;
    SubmenuController& submenus;
    TransferController& transfers;
    TrashController& trash;
    ViewController& view;
  };
  // `id` is the page's, for the jobs it starts.
  PageActions(PageContext& page, luciole::TabId id, Services services, Features features)
      : m_page(page), m_id(id), m_services(services), m_features(features) {}

  // The current folder, and the selected items when `withTargets`.
  luciole::ActionRequest request(bool withTargets) const;
  luciole::ActionRequest requestFor(const Entries& entries) const;
  luciole::ActionState state(Action action, const luciole::ActionRequest& request) const;
  // Whether the request's folder, targets or selection still match the page.
  bool current(const luciole::ActionRequest& request, luciole::ActionScope scope) const;
  bool targetsCurrent(const Entries& targets) const;
  bool operationsBusy() const { return context().operationsBusy; }
  // Whether files of the folder, or this one, can be renamed inline; `ignoreJob` does not count as busy.
  bool canRenameInFolder(const OperationJob* ignoreJob) const;
  bool canRename(const luciole::DirectoryEntry& entry, const OperationJob* ignoreJob) const;

  // On the selection for actions on items, otherwise on the folder.
  void dispatch(Action action);
  void dispatch(Action action, const luciole::ActionRequest& request);

private:
  struct Call {
    Action action;
    const luciole::ActionRequest& request;
    const Entries& targets;
  };

  luciole::ActionContext context() const;
  luciole::ActionContext contextExcluding(const OperationJob* ignoreJob) const;
  // Runs `action` again once the details of its targets are read. False when they already are.
  bool waitForDetails(Action action, const luciole::ActionRequest& request);
  void run(const Call& requested);
  // Back or forward through the column history in Column view, otherwise the folder history.
  void navigateHistory(bool back);
  // Parent folder: the parent Miller column, a new column for the first column's parent, otherwise the parent
  // folder, selecting the folder just left once it loads.
  void leaveFolder();
  void extract(const Call& call);
  void copyFiles(const Call& call);
  void copyPaths(const Call& call);
  void openTerminal(const luciole::Location& target);
  void pin(const Entries& targets);
  void unpin(const Entries& targets);

  PageContext& m_page;
  luciole::TabId m_id;
  Services m_services;
  Features m_features;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
