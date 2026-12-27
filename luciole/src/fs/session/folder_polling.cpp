#include "fs/session/folder_polling.h"

#include "fs/session/folder_patch.h"

#include <chrono>
#include <unordered_set>
#include <utility>

void luciole::FolderPolling::reset() {
  m_probe.reset();
  m_visible.clear();
  m_automount = false;
  m_automountConfig.reset();
  m_sawUnmounted = false;
  m_remount = false;
  m_identity.reset();
  m_scanErrors = 0;
  m_namesFingerprint.reset();
}

void luciole::FolderPolling::setActive(bool active) {
  if (m_active == active) {
    return;
  }
  m_active = active;
  if (!active) {
    m_remount = false;
    stop();
    return;
  }
  m_remount = m_automount;
  if (canProbe()) {
    sync(m_probe.focusCheckDue(std::chrono::steady_clock::now()));
  }
}

void luciole::FolderPolling::setPolicy(FolderProbe::Policy policy) {
  m_probe.setPolicy(std::move(policy));
  if (canProbe()) {
    sync();
  }
}

void luciole::FolderPolling::setVisible(std::vector<std::uint64_t> ids) {
  if (ids.size() > kMaxChildren) {
    ids.resize(kMaxChildren);
  }
  m_visible = std::move(ids);
  if (canProbe()) {
    sync();
  }
}

void luciole::FolderPolling::sync(bool checkNow) {
  m_probe.sync(std::shared_ptr<FolderProbeHost>(m_host.pollingOwner(), this), checkNow);
}

bool luciole::FolderPolling::canProbe() const { return m_active && m_host.pollable(); }

bool luciole::FolderPolling::prepared(bool mounted, std::optional<MountConfiguration> configuration) {
  m_automountConfig = std::move(configuration);
  m_automount = mounted || policy().forceAutomount;
  return m_automount;
}

void luciole::FolderPolling::unmounted() {
  m_sawUnmounted = true;
  sync();
}

void luciole::FolderPolling::identified(FolderIdentity identity) {
  m_identity = identity;
  if (policy().probeDeviceOverride) {
    if (const auto overridden = policy().probeDeviceOverride()) {
      m_identity->device = *overridden;
    }
  }
}

void luciole::FolderPolling::listed(const std::optional<DirectoryStamp>& stamp) {
  if (stamp) {
    m_probe.updateStamp(*stamp);
  }
  sync();
}

void luciole::FolderPolling::scanSucceeded() {
  m_sawUnmounted = false;
  m_scanErrors = 0;
}

bool luciole::FolderPolling::hasProbeChildren() const {
  const auto& snapshot = m_listing.listing();
  if (snapshot.status != DirectoryStatus::Ready || snapshot.entries.empty()) {
    return false;
  }
  return !snapshot.entries.isCatalogue() || !m_visible.empty() || !m_host.recentRows().empty();
}

std::vector<std::string> luciole::FolderPolling::probeChildNames() const {
  std::vector<std::string> names;
  const auto& snapshot = m_listing.listing();
  const auto& entries = snapshot.entries;
  if (snapshot.status != DirectoryStatus::Ready || entries.empty()) {
    return names;
  }
  std::unordered_set<std::string> seen;
  const auto add = [&](std::size_t row) {
    if (const auto* known = entries.known(row); known && !known->name.empty() && seen.insert(known->name).second) {
      names.push_back(known->name);
    }
  };
  if (!m_visible.empty()) {
    const std::unordered_set<std::uint64_t> wanted(m_visible.begin(), m_visible.end());
    for (std::size_t i = 0; i < entries.size() && names.size() < kMaxChildren; ++i) {
      if (wanted.contains(entries.brief(i).id)) {
        add(i);
      }
    }
    if (!names.empty()) {
      return names;
    }
  }
  if (entries.isCatalogue()) {
    for (const auto row : m_host.recentRows()) {
      if (names.size() >= kMaxChildren) {
        break;
      }
      add(row);
    }
    return names;
  }
  for (std::size_t i = 0; i < entries.size() && names.size() < kMaxChildren; ++i) {
    add(i);
  }
  return names;
}

luciole::FolderProbeHost::Target luciole::FolderPolling::probeTarget() const {
  return {
      .automount = m_automount,
      .mountConfig = m_automountConfig,
      .device = m_identity ? std::optional(m_identity->device) : std::nullopt,
      .scanErrors = m_scanErrors
  };
}

bool luciole::FolderPolling::probeUnmounted() {
  if (std::exchange(m_remount, false)) {
    m_host.rescan(false);
    return true;
  }
  m_sawUnmounted = true;
  return false;
}

luciole::FolderProbeHost::Reaction luciole::FolderPolling::probed(const ProbeResult& result) {
  m_probe.markChecked(std::chrono::steady_clock::now());
  m_remount = false;
  const bool wasUnmounted = std::exchange(m_sawUnmounted, false);
  const bool deviceChanged =
      m_automount && result.observedDevice && m_identity && *result.observedDevice != m_identity->device;
  // A successful stat cannot vouch for a failed directory read. Only a completed listing clears its backoff.
  if (wasUnmounted || deviceChanged || m_scanErrors != 0) {
    m_probe.setStampDistrusted(false);
    m_host.rescan(m_scanErrors != 0);
    return {.changed = true, .stampChanged = result.stamp && result.stamp->usable()};
  }
  const auto match = m_probe.compareStamp(result.stamp);
  if (match == FolderProbe::StampMatch::Changed) {
    m_host.rescan(false);
    return {.changed = true, .stampChanged = true};
  }
  if (!m_host.listingIdle()) {
    return {};
  }
  if (namesDiffer(result)) {
    const bool missed = match == FolderProbe::StampMatch::Same;
    if (missed) {
      m_probe.setStampDistrusted(true);
    }
    m_host.rescan(false);
    return {.changed = true, .stampMissedChange = missed};
  }
  return compareChildren(result.observations);
}

bool luciole::FolderPolling::namesDiffer(const ProbeResult& result) {
  const auto& entries = m_listing.listing().entries;
  const bool comparable = result.enumerated
      && result.enumerationComplete
      && (m_entryLimit == 0 || entries.size() < m_entryLimit || result.nameFingerprint.count < entries.size());
  if (!comparable) {
    return false;
  }
  if (!m_namesFingerprint) {
    m_namesFingerprint = computeNamesFingerprint(entries);
  }
  return result.nameFingerprint != *m_namesFingerprint;
}

luciole::FolderProbeHost::Reaction
luciole::FolderPolling::compareChildren(const std::vector<ChildObservation>& observations) {
  std::vector<std::string> changed;
  bool structural = false;
  for (const auto& observation : observations) {
    const auto row = m_listing.findRow(observation.name);
    const auto* known = row ? m_listing.listing().entries.known(*row) : nullptr;
    if (known && childObservationChanged(*known, observation, structural)) {
      changed.push_back(observation.name);
    }
  }
  if (changed.empty()) {
    return {};
  }
  if (structural || changed.size() > FolderPatch::kMaxChildren) {
    m_host.rescan(false);
  } else {
    m_host.patchChildren(std::move(changed), true);
  }
  return {.changed = true};
}
