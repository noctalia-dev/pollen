#include "fs/session/folder_enumeration.h"

#include "fs/background_job.h"
#include "fs/session/entry_reader.h"
#include "i18n/i18n.h"

namespace {
  constexpr int kBatchSize = 64;
} // namespace

luciole::FolderEnumeration::~FolderEnumeration() {
  if (!m_enumerator || g_file_enumerator_is_closed(m_enumerator.get())) {
    return;
  }
  g_file_enumerator_close_async(
      m_enumerator.get(), G_PRIORITY_DEFAULT, nullptr,
      [](GObject* source, GAsyncResult* result, gpointer) {
        g_file_enumerator_close_finish(G_FILE_ENUMERATOR(source), result, nullptr);
      },
      nullptr
  );
}

void luciole::FolderEnumeration::start() {
  const auto attributes = listingAttributes(*m_folder.location, m_folder.local, m_folder.network);
  g_file_enumerate_children_async(
      gioFile(*m_folder.location).get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, G_PRIORITY_DEFAULT,
      gioCancellable(m_cancel),
      [](GObject* source, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::shared_ptr<FolderEnumeration>> self(
            static_cast<std::shared_ptr<FolderEnumeration>*>(data)
        );
        GError* error = nullptr;
        (*self)->m_enumerator.reset(g_file_enumerate_children_finish(G_FILE(source), result, &error));
        const GErrorPtr owned(error);
        if ((*self)->m_cancel.cancelled()) {
          return;
        }
        if (error != nullptr) {
          (*self)->openFailed(fileError(*error));
        } else {
          (*self)->next();
        }
      },
      new std::shared_ptr<FolderEnumeration>(shared_from_this())
  );
}

void luciole::FolderEnumeration::openFailed(FileError error) {
  if (error.kind != FileErrorKind::Unsupported || m_folder.local || m_folder.location->isTrash()) {
    m_host.enumerationEnded({}, std::move(error));
    return;
  }
  runJob<FileError>(
      [location = *m_folder.location, error = std::move(error)] { return directoryOpenError(location, error); },
      [self = shared_from_this()](JobResult<FileError> result) {
        if (!self->m_cancel.cancelled()) {
          self->m_host.enumerationEnded({}, result ? std::move(*result) : std::move(result.error()));
        }
      }
  );
}

void luciole::FolderEnumeration::next() {
  g_file_enumerator_next_files_async(
      m_enumerator.get(), kBatchSize, G_PRIORITY_DEFAULT, gioCancellable(m_cancel),
      [](GObject* source, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::shared_ptr<FolderEnumeration>> self(
            static_cast<std::shared_ptr<FolderEnumeration>*>(data)
        );
        GError* error = nullptr;
        GList* infos = g_file_enumerator_next_files_finish(G_FILE_ENUMERATOR(source), result, &error);
        const GErrorPtr owned(error);
        if (!(*self)->m_cancel.cancelled()) {
          if (error != nullptr) {
            (*self)->m_host.enumerationEnded({}, fileError(*error));
          } else if (infos == nullptr) {
            (*self)->m_host.enumerationEnded({}, std::nullopt);
          } else {
            (*self)->batchRead(infos);
          }
        }
        g_list_free_full(infos, g_object_unref);
      },
      new std::shared_ptr<FolderEnumeration>(shared_from_this())
  );
}

void luciole::FolderEnumeration::batchRead(const GList* infos) {
  const std::size_t count = g_list_length(const_cast<GList*>(infos));
  // Request the next batch before converting this one, so GIO's worker overlaps this thread's work.
  // A batch that can reach the entry limit decides first whether another request is needed.
  const bool prefetch = m_limit == 0 || m_read + count < m_limit;
  if (prefetch) {
    next();
  }
  std::vector<DirectoryEntry> entries;
  entries.reserve(count);
  for (const GList* item = infos; item != nullptr; item = item->next) {
    if (m_limit != 0 && m_read >= m_limit) {
      m_host.enumerationEnded(
          std::move(entries), FileError{FileErrorKind::Unsupported, i18n::tr("location.listing.tree-limit")}
      );
      return;
    }
    entries.push_back(readEntry(G_FILE_INFO(item->data), m_folder.location, m_icons, m_folder.local));
    ++m_read;
  }
  m_host.entriesRead(std::move(entries));
  if (!prefetch && !m_cancel.cancelled()) {
    next();
  }
}
