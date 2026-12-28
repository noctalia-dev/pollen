#pragma once

#include "fs/probe/folder_probe.h"
#include "fs/session/listing_host.h"
#include "fs/system_mounts.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  class FolderPollingHost {
  public:
    // Kept while a check runs; it owns the FolderPolling.
    virtual std::shared_ptr<void> pollingOwner() = 0;
    // The listing is ready, and nothing reads the folder or its rows.
    virtual bool listingIdle() const = 0;
    // The listing is idle, its rows may change, and no live monitor covers the folder.
    virtual bool pollable() const = 0;
    // Catalogue rows with facts, oldest first.
    virtual const std::deque<std::size_t>& recentRows() const = 0;
    // Lists the folder again without showing it as loading.
    virtual void rescan(bool invalidateFacts) = 0;
    // Reads these children again. `invalidateFacts` when their facts may have changed without their stamps.
    virtual void patchChildren(std::vector<std::string> names, bool invalidateFacts) = 0;

  protected:
    ~FolderPollingHost() = default;
  };

  // Keeps a shown folder without a live monitor current: what its periodic checks look at, and whether their results
  // need a rescan. Also knows the folder's automount, which a check must not mount. Main thread only.
  class FolderPolling final : FolderProbeHost {
  public:
    // `entryLimit` is the most entries the listing shows; 0 for all.
    FolderPolling(ListingHost& listing, FolderPollingHost& host, std::size_t entryLimit)
        : m_listing(listing), m_host(host), m_entryLimit(entryLimit) {}

    // Another folder is opened. Polling stays active, and the policy stays.
    void reset();
    void setActive(bool active);
    void setPolicy(FolderProbe::Policy policy);
    const FolderProbe::Policy& policy() const { return m_probe.policy(); }
    // Limits checks of single children to these entries.
    void setVisible(std::vector<std::uint64_t> ids);

    // Starts, reschedules or stops the checks to match the host's state.
    void sync(bool checkNow = false);
    void stop() { m_probe.stop(); }
    bool canProbe() const override;

    // The folder was prepared for listing, with its automount held open when `mounted`. Returns automount().
    bool prepared(bool mounted, std::optional<MountConfiguration> configuration);
    bool automount() const { return m_automount; }
    const std::optional<MountConfiguration>& automountConfig() const { return m_automountConfig; }
    // Something else found the automount unmounted.
    void unmounted();
    void identified(FolderIdentity identity);
    const std::optional<FolderIdentity>& identity() const { return m_identity; }

    void markChecked(std::chrono::steady_clock::time_point now) { m_probe.markChecked(now); }
    // A listing finished with this stamp, if the folder has one.
    void listed(const std::optional<DirectoryStamp>& stamp);
    void namesChanged() { m_namesFingerprint.reset(); }
    // Failed silent rescans in a row.
    std::uint8_t scanErrors() const { return m_scanErrors; }
    void scanFailed() { recordProbeError(m_scanErrors); }
    void scanSucceeded();
    void forgetScanErrors() { m_scanErrors = 0; }

  private:
    static constexpr std::size_t kMaxChildren = 32;

    FolderProbe& probe() override { return m_probe; }
    const Location& probeLocation() const override { return *m_listing.listing().location; }
    bool hasProbeChildren() const override;
    std::vector<std::string> probeChildNames() const override;
    Target probeTarget() const override;
    bool probeUnmounted() override;
    Reaction probed(const ProbeResult& result) override;

    bool namesDiffer(const ProbeResult& result);
    Reaction compareChildren(const std::vector<ChildObservation>& observations);

    ListingHost& m_listing;
    FolderPollingHost& m_host;
    std::size_t m_entryLimit;
    FolderProbe m_probe;
    bool m_active = false;
    std::vector<std::uint64_t> m_visible;
    bool m_automount = false;
    std::optional<MountConfiguration> m_automountConfig;
    bool m_sawUnmounted = false;
    // Showing the folder again mounts an expired automount, once.
    bool m_remount = false;
    std::optional<FolderIdentity> m_identity;
    std::uint8_t m_scanErrors = 0;
    // Of the published names, once a check needed it.
    std::optional<NameFingerprint> m_namesFingerprint;
  };
} // namespace luciole
