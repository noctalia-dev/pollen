#pragma once

#include "fs/cancel_token.h"
#include "fs/directory_session.h"
#include "fs/name_hash.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <glib.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace luciole {
  // The listing whose rows want media facts. It owns its FolderMedia and stops it before going away.
  class FolderMediaHost {
  public:
    virtual const DirectorySnapshot& mediaListing() const = 0;
    // The same rows with more facts filled in. May navigate or destroy the session.
    virtual void publishMedia(DirectoryEntries entries) = 0;

  protected:
    ~FolderMediaHost() = default;
  };

  // Probes the media facts of a folder's files on a worker thread and keeps them across rescans. Requests and probes
  // outlive scan generations, so churn cannot stall publication. Main thread only.
  class FolderMedia : public std::enable_shared_from_this<FolderMedia> {
  public:
    FolderMedia(FolderMediaHost& host, DirectorySession::MediaFactsCheck probe)
        : m_host(host), m_probe(std::move(probe)) {}

    void request(std::size_t index, std::uint64_t id);
    // Continues waiting requests when the loop is idle.
    void queue();
    // Continues them at once: catalogue rows just got the base facts a probe needs.
    void prepare();
    void retain(DirectoryEntry& entry) const;
    void stop();
    // Drops the facts of names the listing no longer contains.
    void prune();
    void forget() { m_byName.clear(); }
    // Fills a search's results from the facts of this folder's own files.
    DirectorySnapshot annotate(DirectorySnapshot search) const;

  private:
    static constexpr std::chrono::milliseconds kPublishInterval{100};

    struct Fact {
      FileType type = FileType::Unknown;
      InternedText contentType;
      std::optional<std::uint64_t> size;
      std::optional<std::uint64_t> modifiedSeconds;
      std::optional<ChangeRevision> contentRevision;
      std::shared_ptr<const EntryMedia> facts;

      static Fact stampOf(const DirectoryEntry& entry) {
        return {
            .type = entry.type,
            .contentType = entry.contentType,
            .size = entry.size,
            .modifiedSeconds = entry.modifiedSeconds,
            .contentRevision = entry.contentRevision,
            .facts = {}
        };
      }
      bool sameStamp(const Fact& other) const {
        return type == other.type
            && contentType == other.contentType
            && size == other.size
            && modifiedSeconds == other.modifiedSeconds
            && contentRevision == other.contentRevision;
      }
    };
    struct Row {
      std::string name;
      Fact stamp;
      bool eligible = false;
    };
    struct Job {
      std::string folder;
      std::vector<Row> rows;
      DirectorySession::MediaFactsCheck probe;
      CancelToken cancel;
    };
    using Facts = std::unordered_map<std::string, Fact, NameHash, std::equal_to<>>;

    void finished(Job& job);
    void publish();
    void schedulePublish();

    FolderMediaHost& m_host;
    DirectorySession::MediaFactsCheck m_probe;
    // Probed facts by name; a rescan keeps them while the file's stamp is unchanged.
    Facts m_byName;
    std::unordered_map<std::size_t, std::uint64_t> m_requested;
    Facts m_pending;
    guint m_idle = 0;
    guint m_publishTimer = 0;
    std::chrono::milliseconds m_publishInterval{kPublishInterval};
    bool m_published = false;
    bool m_running = false;
    CancelToken m_cancel;
  };
} // namespace luciole
