#pragma once

#include "fs/directory_session.h"
#include "fs/probe/probe_job.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  class FolderProbe;

  // The open folder a probe keeps current. Main thread only.
  class FolderProbeHost {
  public:
    struct Target {
      bool automount = false;
      std::optional<MountConfiguration> mountConfig;
      std::optional<std::uint64_t> device;
      std::uint8_t scanErrors = 0; // Failed silent rescans in a row.
    };
    struct Reaction {
      bool changed = false;
      bool stampChanged = false;
      bool stampMissedChange = false; // The names changed under an unchanged stamp.
    };

    virtual FolderProbe& probe() = 0;
    virtual bool canProbe() const = 0;
    // Valid while canProbe().
    virtual const Location& probeLocation() const = 0;
    virtual bool hasProbeChildren() const = 0;
    virtual std::vector<std::string> probeChildNames() const = 0;
    virtual Target probeTarget() const = 0;
    // The folder's automount is not mounted. True when the host started a scan that mounts it.
    virtual bool probeUnmounted() = 0;
    virtual Reaction probed(const ProbeResult& result) = 0;

  protected:
    ~FolderProbeHost() = default;
  };

  // Counts a failed probe or silent rescan toward the backoff steps.
  void recordProbeError(std::uint8_t& errors);

  // What periodic checks know about one session's folder: its change stamp, how far to trust it, and when the folder
  // was last read. Sessions showing the same location share one schedule. Main thread only.
  class FolderProbe {
  public:
    using Policy = DirectorySession::ProbePolicy;
    enum class StampMatch : std::uint8_t { Unknown, Same, Changed };

    const Policy& policy() const { return m_policy; }
    void setPolicy(Policy policy);
    // Forgets the folder; the policy stays.
    void reset();

    const std::optional<DirectoryStamp>& stamp() const { return m_stamp; }
    bool stampSupported() const { return m_stampSupported; }
    // The stamp missed a change, so names are enumerated as often as on a folder without stamps.
    bool stampDistrusted() const { return m_stampDistrusted; }
    void setStampDistrusted(bool distrusted) { m_stampDistrusted = distrusted; }
    // Takes the stamp of a finished listing.
    void updateStamp(const DirectoryStamp& stamp);
    // Compares a probe's stamp; a first stamp is adopted.
    StampMatch compareStamp(const std::optional<DirectoryStamp>& stamp);

    std::chrono::steady_clock::time_point lastChecked() const { return m_lastChecked; }
    void markChecked(std::chrono::steady_clock::time_point now) { m_lastChecked = now; }
    // Whether showing the folder again should check it at once.
    bool focusCheckDue(std::chrono::steady_clock::time_point now) const;

    // Starts, reschedules or stops the periodic checks to match the host's state.
    void sync(const std::shared_ptr<FolderProbeHost>& host, bool kickImmediate = false);
    void stop();
    // The user acted in the folder; checks return to their shortest interval for every session showing it.
    static void notifyActivity(const Location& location);

  private:
    Policy m_policy;
    std::optional<DirectoryStamp> m_stamp;
    bool m_stampSupported = true;
    bool m_stampDistrusted = false;
    std::chrono::steady_clock::time_point m_lastChecked;
    std::string m_uri; // The location it is subscribed under; empty while stopped.
  };
} // namespace luciole
