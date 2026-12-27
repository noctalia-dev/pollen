#include "fs/listing_passes.h"

#include "fs/custom_icons.h"
#include "fs/native_listing.h"
#include "fs/system_mounts.h"

#include <string_view>

namespace {
  constexpr std::size_t kIconSliceEntries = 4096;
}

void luciole::followLinks(LinkPass& job, GCancellable* cancellable) {
  const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
  // Over the network every target icon would cost requests; such links keep their listing's icons.
  const bool readIcons = !networkFilesystem(job.folder);
  const auto mounts = configuredSystemMounts();
  const auto mounted = mounts.empty() ? std::vector<MountedFilesystem>{} : readMountedFilesystems();
  job.complete = true;
  for (const auto& [index, name] : *job.links) {
    if (g_cancellable_is_cancelled(cancellable) != FALSE) {
      job.complete = false;
      break;
    }
    const auto path = std::string(job.folder).append(separator).append(name);
    // Following a link strictly inside an idle automount would activate it just by listing this folder.
    if (!mounts.empty() && symlinkEntersUnmountedAutomount(path, mounts, mounted)) {
      continue;
    }
    if (job.linksToDirectory(path)) {
      job.directoryLinks.insert(index);
    }
    // The target just answered, so following it again for its icon does not risk a second hung worker.
    if (readIcons) {
      if (auto icon = linkTargetIcon(path, mounts)) {
        job.icons.emplace_back(name, std::move(*icon));
      }
    }
  }
}

void luciole::readFolderIcons(IconPass& job, GCancellable* cancellable) {
  job.complete = true;
  // Over the network every folder would cost requests; such folders keep their listing's icons.
  if (job.begin == 0 && networkFilesystem(job.folder)) {
    job.end = job.candidates->size();
    return;
  }
  const auto mounts = configuredSystemMounts();
  const auto deadline = std::chrono::steady_clock::now() + job.interval;
  const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
  for (job.end = job.begin; job.end < job.candidates->size(); ++job.end) {
    if (g_cancellable_is_cancelled(cancellable) != FALSE) {
      job.complete = false;
      break;
    }
    if (job.end > job.begin
        && (job.end - job.begin >= kIconSliceEntries || std::chrono::steady_clock::now() >= deadline)) {
      break;
    }
    const auto& name = (*job.candidates)[job.end];
    const auto path = std::string(job.folder).append(separator).append(name);
    // Opening .directory inside a configured automount would activate it while browsing its parent.
    if (automountFor(Location::fromPath(path), mounts)) {
      continue;
    }
    if (auto icon = customFolderIcon(path)) {
      job.icons.emplace_back(name, std::move(*icon));
    }
  }
}

void luciole::sniffTypes(SniffPass& job, GCancellable* cancellable) {
  const auto deadline = std::chrono::steady_clock::now() + job.interval;
  const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
  for (auto i = job.begin; i < job.names->size() && g_cancellable_is_cancelled(cancellable) == FALSE; ++i) {
    job.types.push_back(sniffContentType(std::string(job.folder).append(separator).append((*job.names)[i])));
    if (std::chrono::steady_clock::now() >= deadline) {
      break;
    }
  }
}
