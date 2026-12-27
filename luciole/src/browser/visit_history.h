#pragma once

#include "browser/directory_model.h"
#include "fs/cancel_token.h"
#include "fs/file_metadata.h"
#include "fs/location.h"
#include "model/directory_options.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace luciole {
  struct BrowseViewport {
    ViewMode mode = ViewMode::Grid;
    int iconSize = kDefaultGridIconSize;
    float vertical = 0;
    float horizontal = 0;
    float withinRow = 0;
    std::optional<EntryId> first = std::nullopt;
    bool grouped = false;
  };

  struct Visit {
    // An entry, found again in a later listing by its URI and only if it is still the same file.
    struct Reference {
      std::string uri;
      FileIdentity identity;
    };

    Location location;
    std::string query;
    BrowseViewport viewport;
    std::vector<Reference> selected;
    std::optional<Reference> focus;
    std::optional<Reference> anchor;
    std::optional<Reference> first;
  };

  // The visited folders, each with the query, selection and scroll position it was left with. Going to a visit restores
  // its selection and position once the folder is listed. Main thread only.
  class VisitHistory {
  public:
    // What a view shows while the identities of those entries are unknown.
    struct UnidentifiedRows {
      DirectoryEntries entries;
      std::vector<EntryId> selected;
      std::optional<EntryId> focus;
      std::optional<EntryId> anchor;
      std::optional<EntryId> first;
      std::unordered_map<EntryId, std::string> uris;

      std::vector<EntryId> ids() const;
    };

    VisitHistory() = default;
    ~VisitHistory() { m_identityToken.cancel(); }
    VisitHistory(const VisitHistory&) = delete;
    VisitHistory& operator=(const VisitHistory&) = delete;

    bool empty() const { return m_visits.empty(); }
    // Neither may be called while empty().
    Visit& current() { return m_visits[m_index]; }
    const Visit& current() const { return m_visits[m_index]; }
    bool canBack() const { return m_index > 0; }
    bool canForward() const { return m_index + 1 < m_visits.size(); }
    // The visited folders up to the current one, oldest first.
    std::vector<Location> locations() const;

    // Makes a new visit the current one, in place of those after the current one.
    void add(const Location& location, const BrowseViewport& viewport);
    void goBack() { --m_index; }
    void goForward() { ++m_index; }
    // Takes the visits of `source`, but nothing it is still restoring.
    void copyVisits(const VisitHistory& source);
    // Keeps what the model shows in the current visit, unless that is still being restored.
    void save(const DirectoryModel& model, const std::string& query, const std::function<BrowseViewport()>& viewport);

    // Changes with every visit, also when going back or forward.
    std::uint64_t serial() const { return m_serial; }
    // The current visit's folder is about to be listed.
    void beginRestore();
    // The user changed the view: what it shows now is not replaced any more.
    void cancelRestore();
    // Selects the current visit's entries once the model has a finished listing. False while their metadata still
    // loads; call it again with the next listing.
    [[nodiscard]] bool restore(DirectoryModel& model);
    // The restore waits for the metadata of so many entries that reading it for the whole folder is faster.
    bool restoreNeedsBulkMetadata() const { return m_bulkMetadata; }
    // Where a finished restore scrolls to, once.
    [[nodiscard]] std::optional<BrowseViewport> takeRestoredViewport();
    // Also changes a restored viewport that was not taken yet.
    void setViewMode(ViewMode mode);

    // Nothing when every entry's identity is known, so that save() keeps them all.
    static std::optional<UnidentifiedRows>
    unidentifiedRows(const DirectoryModel& model, std::optional<EntryId> firstVisible);
    // Reads the identities in the background and puts the rows in the current visit. Then restores it again, starting
    // with the listing `identified` publishes; until then no listing does.
    void identify(UnidentifiedRows rows, std::function<void()> identified);
    // Stops identify() and waiting for metadata: the view shows something else.
    void cancelRequests();

  private:
    std::vector<Visit> m_visits;
    std::size_t m_index = 0;
    std::uint64_t m_serial = 0;
    bool m_restoring = false;
    bool m_bulkMetadata = false;
    std::optional<BrowseViewport> m_restoredViewport;
    CancelToken m_identityToken;
    bool m_identifying = false;
  };
} // namespace luciole
