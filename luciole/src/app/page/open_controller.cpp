#include "app/page/open_controller.h"

#include "app/page/page_context.h"
#include "app/page/program_controller.h"
#include "app/page/recent_controller.h"
#include "browser/browser_controller.h"
#include "browser/miller_columns.h"
#include "platform/file_launcher.h"

#include <string>

bool OpenController::open(const std::vector<luciole::DirectoryEntry>& targets) {
  if (m_miller.enabled()
      && targets.size() == 1
      && targets.front().type == luciole::FileType::Directory
      && !targets.front().symlink
      && m_page.browser().searchQuery().empty()) {
    (void)m_page.browser().model().select(targets.front().id);
    if (m_miller.enter()) {
      return true;
    }
  } else if (m_page.choosing()) {
    if (targets.size() == 1
        && (targets.front().type == luciole::FileType::Directory
            || targets.front().type == luciole::FileType::Mountable)) {
      m_page.browser().activate(targets.front().id);
    } else {
      m_choose(targets);
    }
  } else if (
      targets.size() == 1
      && targets.front().location().isNative()
      && !targets.front().location().isTrash()
      && (targets.front().type == luciole::FileType::Regular || targets.front().symlink)
  ) {
    m_programs.open(m_page.requestFor(targets), [this, target = targets.front()] {
      if (target.type == luciole::FileType::Regular && !target.symlink) {
        recordUse(target);
        m_launcher.open(target.location());
      } else {
        m_page.browser().activate(target.id);
      }
    });
  } else {
    std::vector<luciole::Location> files;
    for (const auto& target : targets) {
      if (target.type == luciole::FileType::Regular) {
        recordUse(target);
        files.push_back(target.location());
      } else {
        m_page.browser().activate(target.id);
      }
    }
    if (!files.empty()) {
      m_launcher.open(files);
    }
  }
  return false;
}

void OpenController::recordUse(const luciole::DirectoryEntry& file) {
  if (file.type == luciole::FileType::Regular && !file.symlink) {
    m_recent.recordUse(file.location(), file.contentType ? *file.contentType : std::string{});
  }
}
