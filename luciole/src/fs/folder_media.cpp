#include "fs/folder_media.h"

#include "fs/gio_interop.h"
#include "fs/gio_ptr.h"
#include "fs/native_listing.h"

#include <algorithm>
#include <gio/gio.h>
#include <string_view>
#include <unordered_set>

namespace {
  // Small batches, so a folder of videos never holds a worker for long.
  constexpr std::size_t kBatch = 8;
  constexpr std::chrono::milliseconds kMaxPublishInterval{1600};

  bool hasMedia(const luciole::DirectoryEntry& entry) {
    const std::string_view type = entry.contentType.value_or("");
    return !entry.metadataFailed
        && !entry.symlink
        && entry.type == luciole::FileType::Regular
        && (type.starts_with("image/") || type.starts_with("video/") || type.starts_with("audio/"));
  }

  void applyMedia(luciole::DirectoryEntry& entry, const std::shared_ptr<const luciole::EntryMedia>& facts) {
    entry.media = facts;
    entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails | luciole::EntryDetails::Media);
  }
} // namespace

void luciole::FolderMedia::request(std::size_t index, std::uint64_t id) {
  const auto& snapshot = m_host.mediaListing();
  if (!m_probe || m_requested.size() >= 1024) {
    return;
  }
  const auto* known = snapshot.entries.known(index);
  if (known && (known->metadataFailed || (known->queriedDetails & EntryDetails::Media) != 0)) {
    return;
  }
  m_requested[index] = id;
  queue();
}

void luciole::FolderMedia::queue() {
  if (m_requested.empty() || m_idle != 0 || m_running) {
    return;
  }
  m_idle = g_idle_add_full(
      G_PRIORITY_DEFAULT_IDLE,
      [](gpointer data) -> gboolean {
        if (const auto self = static_cast<std::weak_ptr<FolderMedia>*>(data)->lock()) {
          self->m_idle = 0;
          self->prepare();
        }
        return G_SOURCE_REMOVE;
      },
      new std::weak_ptr<FolderMedia>(weak_from_this()),
      [](gpointer data) { delete static_cast<std::weak_ptr<FolderMedia>*>(data); }
  );
}

void luciole::FolderMedia::prepare() {
  const auto& snapshot = m_host.mediaListing();
  // Churn and rescans must not gate probing: the probe revalidates the file's stamps and publication
  // revalidates by name, so batches build and publish through both.
  if (m_running || m_requested.empty() || snapshot.status != DirectoryStatus::Ready || !snapshot.location) {
    return;
  }
  const GString folderPath(g_file_get_path(gioFile(*snapshot.location).get()));
  const bool local = folderPath != nullptr;
  auto job = std::make_unique<Job>(local ? folderPath.get() : "", std::vector<Row>{}, m_probe, m_cancel);
  std::unordered_map<std::size_t, std::uint64_t> waiting;
  while (!m_requested.empty() && job->rows.size() < kBatch) {
    const auto found = m_requested.begin();
    const auto [index, id] = *found;
    m_requested.erase(found);
    if (index >= snapshot.entries.size() || snapshot.entries.brief(index).id != id) {
      continue;
    }
    const auto* known = snapshot.entries.known(index);
    if (!known) {
      // A catalogue row waits for its basic facts to name its content type.
      waiting.emplace(index, id);
      continue;
    }
    if ((known->queriedDetails & EntryDetails::Media) != 0) {
      continue;
    }
    Row row;
    row.name = known->name;
    row.stamp = Fact::stampOf(*known);
    row.eligible = local && hasMedia(*known);
    if (const auto pending = m_pending.find(row.name);
        pending != m_pending.end() && pending->second.sameStamp(row.stamp)) {
      continue;
    }
    if (const auto cached = m_byName.find(row.name);
        row.eligible && cached != m_byName.end() && cached->second.sameStamp(row.stamp)) {
      row.stamp.facts = cached->second.facts;
    }
    job->rows.push_back(std::move(row));
  }
  for (const auto& [index, id] : waiting) {
    m_requested.emplace(index, id);
  }
  if (job->rows.empty()) {
    return;
  }
  const bool probes = std::ranges::any_of(job->rows, [](const Row& row) { return row.eligible && !row.stamp.facts; });
  if (!probes) {
    finished(*job);
    return;
  }
  m_running = true;
  auto* task = g_task_new(
      nullptr, gioCancellable(m_cancel),
      [](GObject*, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<std::weak_ptr<FolderMedia>> owner(static_cast<std::weak_ptr<FolderMedia>*>(data));
        auto& pendingJob = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
        // stop() replaces the token; rescans keep it and let in-flight probes publish.
        if (const auto self = owner->lock();
            self && gioCancellable(self->m_cancel) == g_task_get_cancellable(G_TASK(result))) {
          self->finished(pendingJob);
        }
      },
      new std::weak_ptr<FolderMedia>(weak_from_this())
  );
  g_task_set_task_data(task, job.release(), [](gpointer data) { delete static_cast<Job*>(data); });
  g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
    auto& pendingJob = *static_cast<Job*>(data);
    const std::string_view separator = pendingJob.folder.ends_with('/') ? "" : "/";
    // The icon pass's filesystem check: network folders answer completed unknowns without probing.
    const bool isNetwork = networkFilesystem(pendingJob.folder);
    for (auto& row : pendingJob.rows) {
      if (g_cancellable_is_cancelled(cancellable) != FALSE) {
        break;
      }
      if (!isNetwork && row.eligible && !row.stamp.facts) {
        auto facts = pendingJob.probe(
            std::string(pendingJob.folder).append(separator).append(row.name), *row.stamp.contentType, pendingJob.cancel
        );
        if (facts != EntryMedia{}) {
          row.stamp.facts = std::make_shared<const EntryMedia>(std::move(facts));
        }
      }
    }
    g_task_return_boolean(workerTask, TRUE);
  });
  g_object_unref(task);
}

// Answers a freshly read entry that needs no probe, so unchanged files keep their facts across rescans and changed
// ones are probed again. Pinned by testMediaFactsLifecycle.
void luciole::FolderMedia::retain(DirectoryEntry& entry) const {
  if (!m_probe) {
    return;
  }
  // A forced catalogue query carries over the bits of the facts it replaces.
  entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails & ~EntryDetails::Media);
  if (!hasMedia(entry)) {
    applyMedia(entry, nullptr);
  } else if (
      const auto cached = m_byName.find(entry.name);
      cached != m_byName.end() && cached->second.sameStamp(Fact::stampOf(entry))
  ) {
    applyMedia(entry, cached->second.facts);
  }
}

// Abandons every request and probe; the replaced token marks their completions as stale.
void luciole::FolderMedia::stop() {
  m_cancel.cancel();
  m_cancel = CancelToken();
  if (m_idle != 0) {
    g_source_remove(std::exchange(m_idle, 0));
  }
  if (m_publishTimer != 0) {
    g_source_remove(std::exchange(m_publishTimer, 0));
  }
  m_requested.clear();
  m_pending.clear();
  m_publishInterval = kPublishInterval;
  m_published = false;
  m_running = false;
}

void luciole::FolderMedia::finished(Job& job) {
  m_running = false;
  // Publication matches by name and stamp; rescans reorder the listing, so completed batches accumulate until a
  // coalesced publish runs.
  for (const auto& row : job.rows) {
    // Empty answers finish this listing but must retry after refresh (testMediaFactsLifecycle).
    if (row.stamp.facts) {
      m_byName.insert_or_assign(row.name, row.stamp);
    }
    m_pending.insert_or_assign(row.name, row.stamp);
  }
  const bool more = !m_requested.empty();
  queue();
  if (!more || (!m_published && !m_pending.empty())) {
    publish();
    if (!more) {
      m_publishInterval = kPublishInterval;
      m_published = false;
    }
  } else {
    schedulePublish();
  }
}

void luciole::FolderMedia::publish() {
  const auto& snapshot = m_host.mediaListing();
  if (m_publishTimer != 0) {
    g_source_remove(std::exchange(m_publishTimer, 0));
  }
  if (m_pending.empty()) {
    return;
  }
  m_published = true;
  const bool catalogue = snapshot.entries.isCatalogue();
  const auto matchingRow = [&](const DirectoryEntry& entry) -> const Fact* {
    const auto found = m_pending.find(entry.name);
    // Even a blank answer can mask a replacement file (testPendingMediaReplacement).
    return found != m_pending.end() && found->second.sameStamp(Fact::stampOf(entry)) ? &found->second : nullptr;
  };
  bool touched = false;
  DirectoryEntries published;
  if (catalogue) {
    std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
    for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
      if (const auto* known = snapshot.entries.known(i)) {
        auto entry = *known;
        if (const auto* row = matchingRow(entry)) {
          applyMedia(entry, row->facts);
          touched = true;
        }
        facts.emplace_back(i, std::move(entry));
      }
    }
    if (touched) {
      published = snapshot.entries.withFacts(std::move(facts));
    }
  } else {
    std::vector<DirectoryEntry> entries(snapshot.entries.begin(), snapshot.entries.end());
    for (auto& entry : entries) {
      if (const auto* row = matchingRow(entry)) {
        applyMedia(entry, row->facts);
        touched = true;
      }
    }
    if (touched) {
      published = std::move(entries);
    }
  }
  m_pending.clear();
  if (touched) {
    m_host.publishMedia(std::move(published));
  }
}

void luciole::FolderMedia::schedulePublish() {
  if (m_publishTimer != 0 || m_pending.empty()) {
    return;
  }
  m_publishTimer = g_timeout_add_full(
      G_PRIORITY_DEFAULT_IDLE, static_cast<guint>(m_publishInterval.count()),
      [](gpointer data) -> gboolean {
        if (const auto self = static_cast<std::weak_ptr<FolderMedia>*>(data)->lock()) {
          self->m_publishTimer = 0;
          self->publish();
        }
        return G_SOURCE_REMOVE;
      },
      new std::weak_ptr<FolderMedia>(weak_from_this()),
      [](gpointer data) { delete static_cast<std::weak_ptr<FolderMedia>*>(data); }
  );
  m_publishInterval = std::min(2 * m_publishInterval, kMaxPublishInterval);
}

luciole::DirectorySnapshot luciole::FolderMedia::annotate(DirectorySnapshot search) const {
  const auto& snapshot = m_host.mediaListing();
  // Results arrive already answered; only probed facts are worth copying them for.
  if (!snapshot.location || m_byName.empty()) {
    return search;
  }
  const auto folder = *snapshot.location;
  std::unordered_map<std::string_view, const DirectoryEntry*, NameHash, std::equal_to<>> listed;
  for (std::size_t index = 0; index < snapshot.entries.size(); ++index) {
    if (const auto* known = snapshot.entries.known(index)) {
      listed.emplace(known->name, known);
    }
  }
  auto entries = std::vector<DirectoryEntry>(search.entries.begin(), search.entries.end());
  for (auto& entry : entries) {
    entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails | EntryDetails::Media);
    const auto found = entry.location().parent() == folder ? listed.find(entry.name) : listed.end();
    const auto* known = found != listed.end() ? found->second : nullptr;
    if (known
        && known->media
        && known->type == entry.type
        && known->size == entry.size
        && known->modifiedSeconds == entry.modifiedSeconds) {
      entry.media = known->media;
    }
  }
  search.entries = std::move(entries);
  return search;
}

void luciole::FolderMedia::prune() {
  if (m_byName.empty()) {
    return;
  }
  const auto& entries = m_host.mediaListing().entries;
  std::unordered_set<std::string_view, NameHash, std::equal_to<>> listed;
  listed.reserve(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    listed.insert(entries.brief(i).name);
  }
  std::erase_if(m_byName, [&](const auto& item) { return !listed.contains(std::string_view(item.first)); });
}
