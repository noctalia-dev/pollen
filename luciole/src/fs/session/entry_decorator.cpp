#include "fs/session/entry_decorator.h"

#include "fs/background_job.h"
#include "fs/blocking_workers.h"
#include "fs/custom_icons.h"
#include "fs/native_listing.h"
#include "fs/system_mounts.h"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace {
  // An icon slice publishes and gives up its link worker after its interval or this many folders, then queues again
  // behind the other passes; each later slice may run twice as long, up to the maximum.
  constexpr std::size_t kIconSliceEntries = 4096;
  constexpr std::chrono::milliseconds kMaxIconSliceInterval{1600};
} // namespace

void luciole::EntryDecorator::begin(std::string folder) {
  stop();
  m_scan = std::make_shared<Scan>();
  m_scan->folder = std::move(folder);
}

void luciole::EntryDecorator::stop() {
  if (m_scan) {
    m_scan->cancel.cancel();
    m_scan.reset();
  }
}

void luciole::EntryDecorator::forget() {
  m_directoryLinkNames.clear();
  m_icons.clear();
}

void luciole::EntryDecorator::collectLinks(const BrowseCatalogue& catalogue) {
  auto links = std::make_shared<Links>();
  for (std::size_t i = 0; i < catalogue.items.size(); ++i) {
    if (catalogue.items[i].symlink) {
      const auto name = catalogue.brief(i).name;
      links->emplace_back(i, name);
      if (m_directoryLinkNames.contains(name)) {
        m_scan->directoryLinks.insert(i);
      }
    }
  }
  m_scan->links = std::move(links);
}

void luciole::EntryDecorator::collectLinks(std::vector<DirectoryEntry>& entries) {
  auto links = std::make_shared<Links>();
  for (std::size_t i = 0; i < entries.size(); ++i) {
    auto& entry = entries[i];
    if (entry.symlink) {
      links->emplace_back(i, entry.name);
      const bool leadsToFolder = m_directoryLinkNames.contains(entry.name);
      if (leadsToFolder) {
        m_scan->directoryLinks.insert(i);
      }
      entry.setLinksToDirectory(leadsToFolder);
    }
  }
  m_scan->links = std::move(links);
}

void luciole::EntryDecorator::collectFolders(const BrowseCatalogue& catalogue) {
  auto folders = std::make_shared<std::vector<std::string>>();
  for (std::size_t i = 0; i < catalogue.items.size(); ++i) {
    const auto brief = catalogue.brief(i);
    if (!brief.symlink && brief.type == FileType::Directory) {
      folders->emplace_back(brief.name);
    }
  }
  m_scan->folders = std::move(folders);
}

void luciole::EntryDecorator::collectFolders(std::vector<DirectoryEntry>& entries) {
  auto folders = std::make_shared<std::vector<std::string>>();
  for (auto& entry : entries) {
    if (!entry.symlink && entry.type == FileType::Directory) {
      folders->emplace_back(entry.name);
    }
    applyIcon(entry);
  }
  m_scan->folders = std::move(folders);
}

void luciole::EntryDecorator::applyIcon(DirectoryEntry& entry) const {
  if (!entry.symlink && entry.type != FileType::Directory) {
    return;
  }
  if (const auto icon = m_icons.find(entry.name); icon != m_icons.end()) {
    entry.icon = icon->second;
  }
}

void luciole::EntryDecorator::checkLinks() {
  if (!hasLinks()) {
    return;
  }
  BlockingWorkers::links().run([weak = weak_from_this(), scan = m_scan, pass = ++m_scan->linkPass] {
    const auto self = weak.lock();
    if (!self || self->m_scan != scan || scan->linkPass != pass) {
      return false;
    }
    self->followLinks();
    return true;
  });
}

void luciole::EntryDecorator::followLinks() {
  runJob<std::optional<FollowedLinks>>(
      m_scan->cancel,
      [folder = m_scan->folder, links = m_scan->links, check = m_linksToDirectory, cancel = m_scan->cancel] {
        return readLinks(folder, *links, check, cancel);
      },
      [weak = weak_from_this(), scan = m_scan, pass = m_scan->linkPass](JobResult<std::optional<FollowedLinks>> read) {
        BlockingWorkers::links().finished();
        // After a failed pass the links keep what they show.
        if (const auto self = weak.lock();
            self && self->m_scan == scan && scan->linkPass == pass && read && read->has_value()) {
          self->linksFollowed(std::move(**read));
        }
      }
  );
}

std::optional<luciole::EntryDecorator::FollowedLinks> luciole::EntryDecorator::readLinks(
    const std::string& folder, const Links& links, const DirectorySession::LinkTargetCheck& linksToDirectory,
    const CancelToken& cancel
) {
  const std::string_view separator = folder.ends_with('/') ? "" : "/";
  // Over the network every target icon would cost requests; such links keep their listing's icons.
  const bool readsIcons = !networkFilesystem(folder);
  const auto mounts = configuredSystemMounts();
  const auto mounted = mounts.empty() ? std::vector<MountedFilesystem>{} : readMountedFilesystems();
  FollowedLinks followed;
  for (const auto& [index, name] : links) {
    if (cancel.cancelled()) {
      return std::nullopt;
    }
    const auto path = std::string(folder).append(separator).append(name);
    // Following a link strictly inside an idle automount would activate it just by listing this folder.
    if (!mounts.empty() && symlinkEntersUnmountedAutomount(path, mounts, mounted)) {
      continue;
    }
    if (linksToDirectory(path)) {
      followed.directoryLinks.insert(index);
    }
    // The target just answered, so following it again for its icon does not risk a second hung worker.
    if (readsIcons) {
      if (auto icon = linkTargetIcon(path, mounts)) {
        followed.icons.emplace_back(name, std::move(*icon));
      }
    }
  }
  return followed;
}

bool luciole::EntryDecorator::differs(const FollowedLinks& followed) const {
  if (followed.directoryLinks != m_scan->directoryLinks) {
    return true;
  }
  std::unordered_set<std::string_view> withIcon;
  for (const auto& [name, source] : followed.icons) {
    withIcon.insert(name);
    const auto existing = m_icons.find(name);
    if (existing == m_icons.end() || !existing->second || *existing->second != source) {
      return true;
    }
  }
  return std::ranges::any_of(*m_scan->links, [&](const auto& link) {
    return !withIcon.contains(link.second) && m_icons.contains(link.second);
  });
}

void luciole::EntryDecorator::linksFollowed(FollowedLinks followed) {
  if (m_host.rowsFrozen()) {
    if (differs(followed)) {
      m_host.refreshWhenUnfrozen(false);
    }
    return;
  }
  const auto scan = m_scan;
  m_directoryLinkNames.clear();
  for (const auto& [index, name] : *scan->links) {
    if (followed.directoryLinks.contains(index)) {
      m_directoryLinkNames.emplace(name);
    }
  }
  if (followed.directoryLinks != scan->directoryLinks) {
    scan->directoryLinks = std::move(followed.directoryLinks);
    m_host.publishRows(m_host.listing().entries.withDirectoryLinks(scan->directoryLinks));
    if (m_scan != scan) {
      return;
    }
  }
  NameSet changed;
  NameSet withIcon;
  for (auto& [name, source] : followed.icons) {
    withIcon.insert(name);
    setIcon(std::move(name), std::move(source), changed);
  }
  // This pass owns the links' icons: those it found none for, a dangling link's, go.
  for (const auto& [index, name] : *scan->links) {
    if (!withIcon.contains(name) && m_icons.erase(name) != 0) {
      changed.insert(name);
    }
  }
  if (!changed.empty()) {
    publishIcons(changed);
  }
}

void luciole::EntryDecorator::readIcons() {
  if (m_scan->folders->empty()) {
    iconsRead({}); // Nothing to read: drop the previous listing's icons.
  } else {
    queueIconSlice();
  }
}

void luciole::EntryDecorator::queueIconSlice() {
  BlockingWorkers::links().run([weak = weak_from_this(), scan = m_scan] {
    const auto self = weak.lock();
    if (!self || self->m_scan != scan) {
      return false;
    }
    self->startIconSlice();
    return true;
  });
}

void luciole::EntryDecorator::startIconSlice() {
  const auto interval = m_scan->iconInterval;
  m_scan->iconInterval = std::min(2 * interval, kMaxIconSliceInterval);
  runJob<std::optional<IconSlice>>(
      m_scan->cancel,
      [folder = m_scan->folder, names = m_scan->folders, begin = m_scan->iconsChecked, interval,
       cancel = m_scan->cancel] { return readIconSlice(folder, *names, begin, interval, cancel); },
      [weak = weak_from_this(), scan = m_scan](JobResult<std::optional<IconSlice>> read) {
        BlockingWorkers::links().finished();
        // After a failed slice the folders keep what they show.
        if (const auto self = weak.lock(); self && self->m_scan == scan && read && read->has_value()) {
          self->iconsRead(std::move(**read));
        }
      }
  );
}

std::optional<luciole::EntryDecorator::IconSlice> luciole::EntryDecorator::readIconSlice(
    const std::string& folder, const std::vector<std::string>& names, std::size_t begin,
    std::chrono::milliseconds interval, const CancelToken& cancel
) {
  // Over the network every folder would cost requests; such folders keep their listing's icons.
  if (begin == 0 && networkFilesystem(folder)) {
    return IconSlice{.end = names.size(), .icons = {}};
  }
  const auto mounts = configuredSystemMounts();
  const auto deadline = std::chrono::steady_clock::now() + interval;
  const std::string_view separator = folder.ends_with('/') ? "" : "/";
  IconSlice slice{.end = begin, .icons = {}};
  for (; slice.end < names.size(); ++slice.end) {
    if (cancel.cancelled()) {
      return std::nullopt;
    }
    if (slice.end > begin && (slice.end - begin >= kIconSliceEntries || std::chrono::steady_clock::now() >= deadline)) {
      break;
    }
    const auto& name = names[slice.end];
    const auto path = std::string(folder).append(separator).append(name);
    // Opening .directory inside a configured automount would activate it while browsing its parent.
    if (automountFor(Location::fromPath(path), mounts)) {
      continue;
    }
    if (auto icon = customFolderIcon(path)) {
      slice.icons.emplace_back(name, std::move(*icon));
    }
  }
  return slice;
}

// Applies one slice of the icon pass: its icons at once, and once the pass is done, the removal of icons whose
// folders no longer set one. Links' icons are linksFollowed()'s. A pass that isn't done queues its next slice.
void luciole::EntryDecorator::iconsRead(IconSlice slice) {
  const auto scan = m_scan;
  NameSet changed;
  for (auto& [name, source] : slice.icons) {
    scan->iconNames.insert(name);
    setIcon(std::move(name), std::move(source), changed);
  }
  scan->iconsChecked = slice.end;
  const bool done = slice.end >= scan->folders->size();
  if (done) {
    std::unordered_set<std::string_view> links;
    for (const auto& [index, name] : *scan->links) {
      links.insert(name);
    }
    std::erase_if(m_icons, [&](const auto& icon) {
      const bool stale = !scan->iconNames.contains(icon.first) && !links.contains(icon.first);
      if (stale) {
        changed.insert(icon.first);
      }
      return stale;
    });
  }
  if (!changed.empty()) {
    publishIcons(changed);
  }
  if (!done && m_scan == scan) {
    queueIconSlice();
  }
}

// Shares `source` between entries with equal icons, as the listing's own icons do, and records a changed name.
void luciole::EntryDecorator::setIcon(std::string name, FileIconSource source, NameSet& changed) {
  auto& shared = m_scan->sharedIcons;
  auto found = std::ranges::find_if(shared, [&](const auto& icon) { return *icon == source; });
  if (found == shared.end()) {
    shared.push_back(std::make_shared<const FileIconSource>(std::move(source)));
    found = std::prev(shared.end());
  }
  auto [previous, inserted] = m_icons.try_emplace(name, *found);
  if (inserted || !sameIcon(previous->second, *found)) {
    previous->second = *found;
    changed.insert(std::move(name));
  }
}

void luciole::EntryDecorator::publishIcons(const NameSet& names) {
  const auto& listed = m_host.listing().entries;
  const auto refresh = [&](DirectoryEntry& entry) {
    if (!names.contains(entry.name)) {
      return false;
    }
    const auto icon = m_icons.find(entry.name);
    entry.icon = icon != m_icons.end() ? icon->second : m_host.typeIcon(entry);
    return true;
  };
  bool touched = false;
  if (listed.isCatalogue()) {
    // Rows without facts yet take their icon when their facts arrive.
    std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
    for (std::size_t i = 0; i < listed.size(); ++i) {
      if (const auto* known = listed.known(i)) {
        auto entry = *known;
        touched = refresh(entry) || touched;
        facts.emplace_back(i, std::move(entry));
      }
    }
    if (touched) {
      m_host.publishRows(listed.withFacts(std::move(facts)));
    }
    return;
  }
  if (std::ranges::none_of(names, [this](const auto& name) { return m_host.findRow(name).has_value(); })) {
    return;
  }
  std::vector<DirectoryEntry> entries(listed.begin(), listed.end());
  for (auto& entry : entries) {
    touched = refresh(entry) || touched;
  }
  if (touched) {
    m_host.publishRows(std::move(entries));
  }
}
