#include "fs/session/folder_metadata.h"

#include "fs/gio_interop.h"
#include "fs/probe/folder_observation.h"

namespace {
  constexpr const char* kAccessAttributes = G_FILE_ATTRIBUTE_ACCESS_CAN_READ
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE "," G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_TIME_MODIFIED
      ",time::modified-nsec," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
      "," G_FILE_ATTRIBUTE_UNIX_INODE "," G_FILE_ATTRIBUTE_UNIX_NLINK;
  constexpr const char* kFilesystemAttributes = G_FILE_ATTRIBUTE_FILESYSTEM_READONLY
      "," G_FILE_ATTRIBUTE_FILESYSTEM_REMOTE "," G_FILE_ATTRIBUTE_FILESYSTEM_TYPE "," G_FILE_ATTRIBUTE_FILESYSTEM_FREE;
} // namespace

void luciole::FolderMetadata::query() {
  g_file_query_info_async(
      gioFile(*m_folder).get(), kAccessAttributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, G_PRIORITY_DEFAULT,
      gioCancellable(m_cancel),
      [](GObject* source, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::weak_ptr<FolderMetadata>> weak(static_cast<std::weak_ptr<FolderMetadata>*>(data));
        GError* error = nullptr;
        const GioPtr<GFileInfo> info(g_file_query_info_finish(G_FILE(source), result, &error));
        const GErrorPtr owned(error);
        if (const auto self = weak->lock(); self && !self->m_cancel.cancelled() && self->m_accessPending) {
          self->accessRead(info.get(), error);
        }
      },
      new std::weak_ptr<FolderMetadata>(weak_from_this())
  );
  // GVfs serializes administrator authorization, so there the filesystem request waits for the access facts.
  if (!m_folder->isAdmin()) {
    queryFilesystem();
  }
}

void luciole::FolderMetadata::accessRead(GFileInfo* info, const GError* error) {
  m_accessPending = false;
  if (info != nullptr) {
    m_facts.access = readFileAccess(info);
    m_host.folderStamped(readInfoStamp(info, m_local));
  } else if (error != nullptr) {
    m_accessError = fileError(*error);
  }
  if (m_folder->isAdmin()) {
    if (info != nullptr) {
      queryFilesystem();
    } else {
      m_filesystemPending = false;
      m_filesystemError = m_accessError;
    }
  }
  m_host.folderMetadataRead();
}

void luciole::FolderMetadata::queryFilesystem() {
  g_file_query_filesystem_info_async(
      gioFile(*m_folder).get(), kFilesystemAttributes, G_PRIORITY_DEFAULT, gioCancellable(m_cancel),
      [](GObject* source, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::weak_ptr<FolderMetadata>> weak(static_cast<std::weak_ptr<FolderMetadata>*>(data));
        GError* error = nullptr;
        const GioPtr<GFileInfo> info(g_file_query_filesystem_info_finish(G_FILE(source), result, &error));
        const GErrorPtr owned(error);
        if (const auto self = weak->lock(); self && !self->m_cancel.cancelled() && self->m_filesystemPending) {
          self->filesystemRead(info.get(), error);
        }
      },
      new std::weak_ptr<FolderMetadata>(weak_from_this())
  );
}

void luciole::FolderMetadata::filesystemRead(GFileInfo* info, const GError* error) {
  m_filesystemPending = false;
  if (info != nullptr) {
    m_facts.filesystem = readFilesystemInfo(info);
  } else if (error != nullptr) {
    m_filesystemError = fileError(*error);
  }
  m_host.folderMetadataRead();
}

void luciole::FolderMetadata::refreshFilesystem() {
  if (!m_filesystemPending) {
    m_filesystemPending = true;
    m_filesystemError.reset();
    queryFilesystem();
  }
}

void luciole::FolderMetadata::abandon() {
  m_accessPending = false;
  m_filesystemPending = false;
}
