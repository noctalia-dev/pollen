#pragma once

#include "fs/cancel_token.h"
#include "fs/native_listing.h"
#include "fs/session/listing_host.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <glib.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace luciole {
  // The listing whose catalogue rows want facts.
  class CatalogueFactsHost {
  public:
    struct Source {
      std::shared_ptr<const Location> folder;
      bool network = false;
    };
    // Empty while a scan runs or is due: its listing may replace the rows.
    virtual std::optional<Source> factsSource() const = 0;
    // Fills in what is already known about a freshly read row.
    virtual void completeRow(DirectoryEntry& entry) const = 0;
    // As ListingHost::publishRows().
    virtual void publishFacts(DirectoryEntries entries) = 0;
    // The folder no longer matches the catalogue. `forced` when the facts were being read again.
    virtual void catalogueOutdated(const CatalogueValidation& validation, bool forced) = 0;

  protected:
    ~CatalogueFactsHost() = default;
  };

  // Queries the facts of the rows in use of a browse catalogue, which lists only names and kinds, and keeps the most
  // recent ones. Requests hold row indices of the published catalogue. Main thread only.
  class CatalogueFacts : public std::enable_shared_from_this<CatalogueFacts> {
  public:
    CatalogueFacts(ListingHost& listing, CatalogueFactsHost& host) : m_listing(listing), m_host(host) {}

    void request(std::size_t index, std::uint64_t id, std::uint8_t details);
    // Reads the facts of these rows again if they have any.
    void refresh(const std::vector<std::size_t>& indices);
    void refreshAll() { refresh({m_recent.begin(), m_recent.end()}); }
    // The same by name. Returns false, reading nothing, when one is not listed, or is a folder off the network,
    // whose icon may have changed too.
    bool refresh(const std::vector<std::string>& names, bool network);
    // Continues waiting requests when the loop is idle.
    void queue();
    // Continues requests to read facts again, which wait while the rows are frozen.
    void resumeRefresh();
    // Abandons the running query. Its rows and the waiting ones stay requested only with `keepRequests`.
    void stop(bool keepRequests);
    // A new listing replaced the rows.
    void clear();
    // Rows with facts, oldest first.
    const std::deque<std::size_t>& recent() const { return m_recent; }

  private:
    using Rows = std::unordered_map<std::size_t, std::uint8_t>;
    struct Reply {
      std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
      CatalogueValidation validation;
    };

    static Reply read(
        const DirectoryEntries& entries, const CatalogueFactsHost::Source& source,
        const std::vector<std::pair<std::size_t, std::uint8_t>>& rows, const CancelToken& cancel
    );

    void prepare();
    void finished(const DirectoryEntries& entries, const Rows& forced, Reply reply);
    void requeue();

    ListingHost& m_listing;
    CatalogueFactsHost& m_host;
    // Optional columns wanted by row.
    Rows m_requested;
    // Requested rows whose facts are read even when known.
    std::unordered_set<std::size_t> m_forced;
    std::deque<std::size_t> m_recent;
    Rows m_inFlight;
    guint m_idle = 0;
    bool m_running = false;
    CancelToken m_cancel;
  };
} // namespace luciole
