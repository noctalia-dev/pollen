#pragma once

#include "fs/name_hash.h"
#include "fs/native_listing.h"
#include "fs/probe/folder_observation.h"
#include "fs/system_mounts.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <gio/gio.h>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace luciole {
  enum class ProbeStatus : std::uint8_t { Ok, Failed, Unmounted };

  struct ProbeResult {
    ProbeStatus status = ProbeStatus::Failed;
    std::optional<DirectoryStamp> stamp;
    std::optional<std::uint64_t> observedDevice;
    std::vector<ChildObservation> observations;
    // The names were enumerated; without enumerationComplete the fingerprint covers only some of them.
    bool enumerated = false;
    bool enumerationComplete = false;
    NameFingerprint nameFingerprint;
  };

  // One blocking check of a folder and a few of its children, for every session that shows it. It holds copies only,
  // so a worker thread can run it while those sessions change.
  struct ProbeJob : ProbeResult {
    explicit ProbeJob(Location value) : location(std::move(value)) {}
    Location location;
    std::optional<std::string> nativePath;
    bool hasAutomount = false;
    std::optional<MountConfiguration> mountConfig;
    std::function<bool()> automountMountedCheck;
    std::function<std::optional<std::uint64_t>()> deviceOverride;
    std::vector<std::uint64_t> expectedDevices;
    std::vector<DirectoryStamp> knownStamps;
    bool anyUnstamped = false;
    bool allKnownUnstamped = false;
    bool forceUnstamped = false;
    bool forceStaticStamp = false;
    bool enumerateFallback = false;
    std::vector<std::string> childNames;
    std::unordered_set<std::string, NameHash, std::equal_to<>> wantedChildren;
    std::size_t nextCursor = 0;
    bool cancelled = false;
    bool probedChildren = false;
  };

  // Fills the job's result. Blocks; call it on a worker thread.
  void runProbe(ProbeJob& job, GCancellable* cancellable);
} // namespace luciole
