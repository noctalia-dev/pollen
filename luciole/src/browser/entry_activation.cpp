#include "browser/entry_activation.h"

#include "fs/file_query.h"
#include "i18n/i18n.h"

#include <algorithm>

void luciole::EntryActivation::activate(EntryId id) {
  const auto* entry = m_model.entry(id);
  if (entry == nullptr || !std::ranges::contains(m_model.rows(), id)) {
    return;
  }
  const auto location = entry->location();
  if (location.isTrash()) {
    if (entry->type == FileType::Directory && !entry->symlink) {
      m_host.open(location);
    } else {
      m_host.showMessage(i18n::tr("location.open.trashed-item"));
    }
  } else if (location.isRecent()) {
    // A Recent item opens its file, or enters its folder.
    if (const auto* target = entry->recentTarget(); target && entry->type == FileType::Directory) {
      m_host.open(*target);
    } else if (target && m_openFile) {
      openFile(*target);
    } else {
      m_host.showMessage(i18n::tr("location.open.recent-not-file"));
    }
  } else if (entry->symlink) {
    queryFileType(
        location, m_token,
        [this, id, link = location, token = m_token](const std::expected<FileType, FileError>& type) {
          // Destroying the activation cancels the token too.
          if (!token.cancelled() && (type || type.error().kind != FileErrorKind::Cancelled)) {
            linkChecked(id, link, type);
          }
        }
    );
  } else if (entry->type == FileType::Shortcut) {
    if (const auto* target = entry->shortcutTarget(); target && *target != location) {
      m_host.open(*target);
    } else {
      m_host.showMessage(i18n::tr("location.open.network-no-target"));
    }
  } else if (entry->type == FileType::Mountable) {
    m_host.openMountable(location);
  } else if (entry->type == FileType::Directory) {
    m_host.open(location);
  } else {
    openFile(location);
  }
}

void luciole::EntryActivation::cancel() {
  m_token.cancel();
  m_token = CancelToken{};
}

void luciole::EntryActivation::linkChecked(
    EntryId id, const Location& link, const std::expected<FileType, FileError>& type
) {
  const auto* entry = m_model.entry(id);
  if (!entry || entry->location() != link || !std::ranges::contains(m_model.rows(), id)) {
    return;
  }
  if (!type) {
    m_host.showMessage(type.error().message);
  } else if (*type == FileType::Directory) {
    m_host.open(link);
  } else {
    openFile(link);
  }
}

void luciole::EntryActivation::openFile(const Location& file) {
  if (m_openFile) {
    // The callback may destroy this object.
    const auto callback = m_openFile;
    callback(file);
  } else {
    m_host.showMessage(i18n::tr("location.open.files-unsupported"));
  }
}
