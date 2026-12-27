#pragma once

#include "fs/cancel_token.h"
#include "fs/name_hash.h"
#include "fs/session/listing_host.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace luciole {
  // What a local listing shows for links and folders beyond their names: whether a link leads to a folder, and custom
  // icons. Finding out can block, so it happens on the shared link workers once the listing is published. A rescan
  // keeps the previous answers until its own passes check again. Main thread only.
  class EntryDecorator : public std::enable_shared_from_this<EntryDecorator> {
  public:
    EntryDecorator(ListingHost& host, DirectorySession::LinkTargetCheck linksToDirectory)
        : m_host(host), m_linksToDirectory(std::move(linksToDirectory)) {}

    // Starts over for a new scan of `folder`, a local path. The collected rows below belong to that scan.
    void begin(std::string folder);
    void stop();
    // Drops the answers kept across rescans.
    void forget();

    // Records the scan's links, and gives them their previous target kind.
    void collectLinks(const BrowseCatalogue& catalogue);
    void collectLinks(std::vector<DirectoryEntry>& entries);
    bool hasLinks() const { return m_scan && !m_scan->links->empty(); }
    // Indices of the scan's links that lead to folders, as far as known.
    const std::unordered_set<std::size_t>& directoryLinks() const { return m_scan->directoryLinks; }
    // Records the scan's folders, and gives folders and links their previous icon.
    void collectFolders(const BrowseCatalogue& catalogue);
    void collectFolders(std::vector<DirectoryEntry>& entries);
    // Gives a freshly read entry its custom icon.
    void applyIcon(DirectoryEntry& entry) const;

    // Follow the links and read the folders' icons, for the published scan.
    void checkLinks();
    void readIcons();

  private:
    using NameSet = std::unordered_set<std::string, NameHash, std::equal_to<>>;
    using Links = std::vector<std::pair<std::size_t, std::string>>;
    using Icons = std::vector<std::pair<std::string, FileIconSource>>;
    static constexpr std::chrono::milliseconds kIconSliceInterval{100};

    struct Scan {
      std::string folder;
      CancelToken cancel;
      std::shared_ptr<const Links> links = std::make_shared<const Links>();
      std::unordered_set<std::size_t> directoryLinks;
      // The newest link pass; older ones may still wait or run, and their results are dropped.
      std::uint64_t linkPass = 0;
      // Links get their icons from the link pass, which already follows them, so a link to a hung mount blocks one
      // worker rather than both.
      std::shared_ptr<const std::vector<std::string>> folders = std::make_shared<const std::vector<std::string>>();
      // How many folders the icon pass has read, the names among them with an icon, and those icons, shared between
      // entries with equal ones.
      std::size_t iconsChecked = 0;
      NameSet iconNames;
      std::vector<SharedFileIcon> sharedIcons;
      std::chrono::milliseconds iconInterval = kIconSliceInterval;
    };
    struct FollowedLinks {
      std::unordered_set<std::size_t> directoryLinks;
      Icons icons;
    };
    struct IconSlice {
      std::size_t end = 0;
      Icons icons;
    };

    // Worker threads. They return nothing when cancelled part way.
    static std::optional<FollowedLinks> readLinks(
        const std::string& folder, const Links& links, const DirectorySession::LinkTargetCheck& linksToDirectory,
        const CancelToken& cancel
    );
    static std::optional<IconSlice> readIconSlice(
        const std::string& folder, const std::vector<std::string>& names, std::size_t begin,
        std::chrono::milliseconds interval, const CancelToken& cancel
    );

    void followLinks();
    void linksFollowed(FollowedLinks followed);
    bool differs(const FollowedLinks& followed) const;
    void queueIconSlice();
    void startIconSlice();
    void iconsRead(IconSlice slice);
    void setIcon(std::string name, FileIconSource source, NameSet& changed);
    void publishIcons(const NameSet& names);

    ListingHost& m_host;
    DirectorySession::LinkTargetCheck m_linksToDirectory;
    std::shared_ptr<Scan> m_scan;
    // Names of the published links that lead to folders.
    NameSet m_directoryLinkNames;
    // Icons that replace the listing's own: a link's target icon, a folder's custom icon.
    std::unordered_map<std::string, SharedFileIcon, NameHash, std::equal_to<>> m_icons;
  };
} // namespace luciole
