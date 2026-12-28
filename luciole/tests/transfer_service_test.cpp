#include "fs/cancel_token.h"
#include "fs/posix_fd.h"
#include "fs/removable_block_device.h"
#include "operations/transfer/transfer_estimate.h"
#include "operations/transfer/transfer_rate.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace test;

  // Progress meters are measured before the first byte moves: byte and file totals are known while
  // a job runs, a bounded scan stays an honest lower bound, and a transfer with no measurable
  // payload reports no totals at all.
  void testProgress(Pump& pump) {
    Fixture fixture;
    write(fixture.source("plain"), std::string(4096, 'a'));
    fs::create_directories(fixture.source("tree/nested"));
    write(fixture.source("tree/inner"), std::string(1024, 'c'));
    write(fixture.source("tree/nested/leaf"), std::string(2048, 'b'));
    luciole::CancelToken token;
    const auto folder = luciole::estimateSource(location(fixture.source("tree")), token, {});
    TEST_CHECK(folder.bytes == 1024 + 2048 && folder.files == 2 && !folder.partial);
    const auto single = luciole::estimateSource(location(fixture.source("plain")), token, {});
    TEST_CHECK(single.bytes == 4096 && single.files == 1);
    // A folder publishes running totals as it is scanned instead of one answer at the end.
    std::vector<std::uint64_t> samples;
    const auto counted = luciole::estimateSource(location(fixture.source("tree")), token, [&](const auto& value) {
      samples.push_back(value.bytes);
    });
    TEST_CHECK(samples.size() >= 2 && samples.front() == 0 && samples.back() == counted.bytes);
    // The bounded network-mount walker reports exact totals within budget and marks partial when budget expires.
    std::vector<std::uint64_t> netSamples;
    const auto netFolder = luciole::estimateSource(
        location(fixture.source("tree")), token, [&](const auto& value) { netSamples.push_back(value.bytes); },
        {.networkBudget = std::chrono::seconds(5), .forceNetworkWalk = true}
    );
    TEST_CHECK(netFolder.bytes == 1024 + 2048 && netFolder.files == 2 && !netFolder.partial);
    TEST_CHECK(netSamples.size() >= 2 && netSamples.front() == 0 && netSamples.back() == netFolder.bytes);
    const auto netBounded = luciole::estimateSource(
        location(fixture.source("tree")), token, {},
        {.networkBudget = std::chrono::milliseconds(0), .forceNetworkWalk = true}
    );
    TEST_CHECK(netBounded.partial && netBounded.network);
    // Cancellation stops a native walk cleanly before start and mid-scan, leaving a partial lower bound.
    {
      luciole::CancelToken cancelled;
      cancelled.cancel();
      const auto stopped = luciole::estimateSource(location(fixture.source("tree")), cancelled, {});
      TEST_CHECK(stopped.partial && stopped.files == 0 && stopped.bytes == 0);

      fs::create_directories(fixture.source("cancel_mid"));
      for (int i = 0; i < 80; ++i) {
        write(fixture.source("cancel_mid/f" + std::to_string(i)), "x");
      }
      luciole::CancelToken midCancel;
      const auto midStopped =
          luciole::estimateSource(location(fixture.source("cancel_mid")), midCancel, [&](const auto& value) {
            if (value.files > 0) {
              midCancel.cancel();
            }
          });
      TEST_CHECK(midStopped.partial && midStopped.files > 0 && midStopped.files < 80);
      fs::remove_all(fixture.source("cancel_mid"));
    }
    // Symlink target lengths never inflate byte totals on local folders, and provider regular-file-only
    // estimation skips symlinks while marking totals partial so file counts match ProviderTransfer.
    {
      fs::create_directories(fixture.source("links_only"));
      fs::create_symlink("a_long_target_path_that_never_streams", fixture.source("links_only/sym"));
      const auto linkFolder = luciole::estimateSource(location(fixture.source("links_only")), token, {});
      TEST_CHECK(linkFolder.bytes == 0 && linkFolder.files == 1 && !linkFolder.partial);

      write(fixture.source("links_only/empty"), "");
      const auto providerEstimate =
          luciole::estimateSource(location(fixture.source("links_only")), token, {}, {.regularFilesOnly = true});
      TEST_CHECK(providerEstimate.bytes == 0 && providerEstimate.files == 1 && providerEstimate.partial);
      const auto providerLinkOnly =
          luciole::estimateSource(location(fixture.source("links_only/sym")), token, {}, {.regularFilesOnly = true});
      TEST_CHECK(providerLinkOnly.bytes == 0 && providerLinkOnly.files == 0 && providerLinkOnly.partial);
    }
    // Duplicate and nested selections are deduplicated before estimation so totals are never inflated.
    {
      luciole::TransferService dedup;
      pump.run(
          dedup,
          {location(fixture.source("tree")), location(fixture.source("tree/inner")), location(fixture.source("tree"))},
          fixture.destination(""), TransferAction::Copy
      );
      const auto stats = dedup.progress();
      TEST_CHECK(stats.bytesTotal == 1024 + 2048 && stats.bytes == stats.bytesTotal && stats.filesTotal == 2);
      fs::remove_all(fixture.destination("tree"));
    }
    // Selecting a symlink-to-directory alongside a file reached through that symlink copies both;
    // executor-side coverage ensures the file's payload bytes are still measured.
    {
      fs::create_directory_symlink(fixture.source("tree"), fixture.source("tree_link"));
      luciole::TransferService symlinked;
      pump.run(
          symlinked, {location(fixture.source("tree_link")), location(fixture.source("tree_link/inner"))},
          fixture.destination(""), TransferAction::Copy
      );
      const auto stats = symlinked.progress();
      TEST_CHECK(stats.bytesTotal == 1024 && stats.bytes == 1024 && stats.filesTotal == 2 && stats.files == 2);
      fs::remove(fixture.destination("tree_link"));
      fs::remove(fixture.destination("inner"));
      fs::remove(fixture.source("tree_link"));
    }
    // Rate smoothing clears stale ETA after a full 3-second stall even with 200ms timer ticks, then recovers,
    // and large reflink or saturating deltas above 2^63 do not overflow or trigger llround domain errors.
    {
      luciole::TransferRateMeter meter;
      const auto t0 = luciole::TransferRateMeter::Clock::now();
      (void)meter.sampleAt(t0, 0);
      const auto burst = meter.sampleAt(t0 + std::chrono::milliseconds(500), 500000);
      TEST_CHECK(burst.live && *burst.live > 0 && burst.smoothed && *burst.smoothed > 0);
      luciole::TransferRateMeter::Reading stalled;
      for (int step = 1; step <= 16; ++step) {
        stalled = meter.sampleAt(t0 + std::chrono::milliseconds(500 + step * 200), 500000);
      }
      TEST_CHECK(stalled.live && *stalled.live == 0 && !stalled.smoothed);
      const auto recovered = meter.sampleAt(t0 + std::chrono::milliseconds(4200), 1000000);
      TEST_CHECK(recovered.live && *recovered.live > 0 && recovered.smoothed && *recovered.smoothed > 0);

      luciole::TransferRateMeter huge;
      (void)huge.sampleAt(t0, 0);
      constexpr std::uint64_t kTwentyTiB = 20ULL * 1024ULL * 1024ULL * 1024ULL * 1024ULL;
      const auto reflink = huge.sampleAt(t0 + std::chrono::milliseconds(500), kTwentyTiB);
      TEST_CHECK(reflink.live && *reflink.live == kTwentyTiB * 2ULL);

      luciole::TransferRateMeter saturated;
      (void)saturated.sampleAt(t0, 0);
      const auto maxRate =
          saturated.sampleAt(t0 + std::chrono::milliseconds(500), std::numeric_limits<std::uint64_t>::max());
      TEST_CHECK(
          maxRate.live == std::numeric_limits<std::uint64_t>::max()
          && maxRate.smoothed == std::numeric_limits<std::uint64_t>::max()
      );
    }
    // Unsupported remote sources skip estimation and keep provider rejection errors intact.
    {
      luciole::TransferService unsupported;
      pump.run(
          unsupported, {luciole::Location::fromUri("http://example.invalid/item")}, fixture.destination(""),
          TransferAction::Copy
      );
      TEST_CHECK(
          unsupported.results().size() == 1
          && unsupported.results().front().outcome == TransferOutcome::Failed
          && !unsupported.progress().bytesTotal
      );
    }
    luciole::TransferService service;
    pump.run(
        service, {location(fixture.source("plain")), location(fixture.source("tree"))}, fixture.destination(""),
        TransferAction::Copy
    );
    const auto copied = service.progress();
    TEST_CHECK(copied.bytesTotal == 4096 + 1024 + 2048 && copied.bytes == copied.bytesTotal);
    TEST_CHECK(copied.filesTotal == 3 && copied.files == 3);
    TEST_CHECK(copied.total == 2 && copied.completed == 2);
    TEST_CHECK(!copied.estimating && !copied.partial);
    // A finished job has no live speed, and a link transfer has no payload to measure.
    TEST_CHECK(!copied.bytesPerSecond);
    luciole::TransferService links;
    pump.run(links, {location(fixture.source("plain"))}, fixture.destination("tree"), TransferAction::Link);
    const auto linked = links.progress();
    TEST_CHECK(!linked.bytesTotal && !linked.filesTotal && !linked.estimating && linked.completed == 1);
    // A same-device move renames, so it writes no payload bytes and must claim no byte total.
    write(fixture.source("later"), "renamed later");
    luciole::TransferService moved;
    pump.run(moved, {location(fixture.source("later"))}, fixture.destination(""), TransferAction::Move);
    const auto renamed = moved.progress();
    TEST_CHECK(!renamed.bytesTotal && !renamed.filesTotal && !renamed.estimating);
    TEST_CHECK(renamed.completed == 1 && renamed.total == 1 && renamed.bytes == 0);
    TEST_CHECK(fs::exists(fixture.destination("later")) && !fs::exists(fixture.source("later")));
    // A mixed-mount move (one same-mount rename + one cross-mount copy) preserves the exact total of the
    // cross-mount source without marking it partial on its expected EXDEV.
    if (::access("/dev/shm", W_OK) == 0) {
      Fixture remote("/dev/shm");
      struct stat destStat{};
      struct stat remoteStat{};
      if (::stat(fixture.destination("").c_str(), &destStat) == 0
          && ::stat(remote.source("").c_str(), &remoteStat) == 0
          && destStat.st_dev != remoteStat.st_dev) {
        write(fixture.source("local_rename"), "same mount");
        write(remote.source("cross_copy"), std::string(1536, 'z'));
        luciole::TransferService mixed;
        pump.run(
            mixed, {location(fixture.source("local_rename")), location(remote.source("cross_copy"))},
            fixture.destination(""), TransferAction::Move
        );
        const auto stats = mixed.progress();
        TEST_CHECK(
            stats.bytesTotal == 1536
            && stats.bytes == 1536
            && stats.filesTotal == 1
            && stats.files == 1
            && !stats.partial
        );
        TEST_CHECK(fs::exists(fixture.destination("local_rename")) && fs::exists(fixture.destination("cross_copy")));
      }
    }
  }
  void testPause(Pump& pump) {
    Fixture fixture;
    // A wide tree passes scan and copy checkpoints constantly, so a pause parks the worker early.
    fs::create_directory(fixture.source("tree"));
    for (int i = 0; i < 4000; ++i) {
      write(fixture.source(std::format("tree/leaf{}", i)), "x");
    }
    luciole::TransferService service;
    TEST_CHECK(
        service.start({{location(fixture.source("tree"))}, location(fixture.destination("")), TransferAction::Copy})
    );
    TEST_CHECK(service.canPause());
    service.pause();
    TEST_CHECK(service.paused() && service.canPause());
    pump.pumpFor(std::chrono::seconds(2));
    TEST_CHECK(service.busy());
    const auto frozen = service.progress();
    pump.pumpFor(std::chrono::milliseconds(500));
    const auto parked = service.progress();
    TEST_CHECK(service.busy() && parked.bytes == frozen.bytes && parked.completed == frozen.completed);
    // Any park position qualifies: measuring, measured with a pending copy, or bytes already moved.
    TEST_CHECK(parked.estimating || parked.bytes > 0 || parked.total > 0);
    // A paused job still cancels: the park releases and nothing unpublished lands.
    service.cancel();
    pump.until([&] { return !service.busy(); });
    TEST_CHECK(service.results().size() == 1 && service.results().front().outcome == TransferOutcome::Cancelled);
    TEST_CHECK(fs::is_empty(fixture.destination("")));
    // A pause stops a running size scan itself: with the scan half done the published totals freeze,
    // the estimate stays unfinished while parked, and nothing copies after a cancel.
    fs::create_directory(fixture.source("wide"));
    for (int i = 0; i < 40000; ++i) {
      write(fixture.source(std::format("wide/leaf{}", i)), "x");
    }
    luciole::TransferService scanning;
    TEST_CHECK(
        scanning.start({{location(fixture.source("wide"))}, location(fixture.destination("")), TransferAction::Copy})
    );
    pump.until([&] {
      const auto partial = scanning.progress();
      return partial.estimating && partial.bytesTotal && *partial.bytesTotal >= 20000;
    });
    scanning.pause();
    pump.pumpFor(std::chrono::milliseconds(500));
    const auto midScan = scanning.progress();
    pump.pumpFor(std::chrono::milliseconds(500));
    const auto frozenScan = scanning.progress();
    TEST_CHECK(frozenScan.estimating && midScan.bytesTotal == frozenScan.bytesTotal);
    scanning.cancel();
    pump.until([&] { return !scanning.busy(); });
    TEST_CHECK(fs::is_empty(fixture.destination("")));
    // Resume continues the same job to completion.
    luciole::TransferService resuming;
    TEST_CHECK(
        resuming.start({{location(fixture.source("tree"))}, location(fixture.destination("")), TransferAction::Copy})
    );
    resuming.pause();
    pump.pumpFor(std::chrono::milliseconds(500));
    TEST_CHECK(resuming.busy());
    resuming.resume();
    TEST_CHECK(!resuming.paused());
    pump.until([&] { return !resuming.busy(); });
    TEST_CHECK(fs::exists(fixture.destination("tree/leaf3999")));
    TEST_CHECK(!resuming.canPause() && !resuming.paused());
    // A link transfer has nothing to pause between, so pause is refused.
    fs::create_directory(fixture.root / "linkdest");
    luciole::TransferService links;
    TEST_CHECK(
        links.start({{location(fixture.source("tree"))}, location(fixture.root / "linkdest"), TransferAction::Link})
    );
    TEST_CHECK(!links.canPause());
    links.pause();
    TEST_CHECK(!links.paused());
    pump.until([&] { return !links.busy(); });
  }
  void testRemovableDevices() {
    Fixture fixture;
    constexpr std::string_view mounts = "41 1 0:37 /@ /media/usb rw - btrfs /dev/sdb1 rw\n"
                                        "42 1 0:37 /@home /media/home rw - btrfs /dev/sdb1 rw\n"
                                        "43 1 0:70 / /media/t rw - fuseblk /dev/mapper/portable\\040disk rw\n"
                                        "44 1 0:71 / /mnt/n rw - nfs4 server:/export rw\n"
                                        "45 1 0:72 / /mnt/s rw - smb3 //server/share rw\n";
    const auto usb = luciole::transfer::mountInfo(mounts, 41);
    const auto subvolume = luciole::transfer::mountInfo(mounts, 42);
    TEST_CHECK(usb && subvolume && usb->type == "btrfs" && usb->source == "/dev/sdb1");
    TEST_CHECK(usb && subvolume && usb->filesystem == subvolume->filesystem);
    TEST_CHECK(luciole::transfer::mountInfo(mounts, 43)->source == "/dev/mapper/portable disk");
    TEST_CHECK(!luciole::transfer::mountInfo(mounts, 999));
    const auto nfsEntry = luciole::transfer::mountInfo(mounts, 44);
    const auto smbEntry = luciole::transfer::mountInfo(mounts, 45);
    TEST_CHECK(nfsEntry && nfsEntry->type == "nfs4" && nfsEntry->source == "server:/export");
    TEST_CHECK(smbEntry && smbEntry->type == "smb3" && smbEntry->source == "//server/share");

    using luciole::transfer::kDefaultPaceLimit;
    using luciole::transfer::kSmbPaceLimit;
    using luciole::transfer::mountPaceLimit;
    TEST_CHECK(mountPaceLimit("nfs") == kDefaultPaceLimit && mountPaceLimit("nfs4") == kDefaultPaceLimit);
    TEST_CHECK(mountPaceLimit("smbfs") == kDefaultPaceLimit && mountPaceLimit("ncpfs") == kDefaultPaceLimit);
    TEST_CHECK(mountPaceLimit("cifs") == kSmbPaceLimit && mountPaceLimit("smb3") == kSmbPaceLimit);
    TEST_CHECK(mountPaceLimit("fuse.sshfs") == kDefaultPaceLimit && mountPaceLimit("fuse.rclone") == kDefaultPaceLimit);
    TEST_CHECK(mountPaceLimit("fuse.gvfsd-fuse") == kDefaultPaceLimit && mountPaceLimit("9p") == kDefaultPaceLimit);
    TEST_CHECK(mountPaceLimit("ceph") == kDefaultPaceLimit && mountPaceLimit("fuse.davfs") == kDefaultPaceLimit);
    TEST_CHECK(mountPaceLimit("ext4") == 0 && mountPaceLimit("btrfs") == 0 && mountPaceLimit("tmpfs") == 0);
    TEST_CHECK(mountPaceLimit("fuseblk") == 0 && mountPaceLimit("fuse.encfs") == 0);

    // Put a decoy removable file above devices/ to verify the ancestor walk stops at devices/.
    write(fixture.root / "removable", "1");
    const auto busUsb = fixture.root / "bus/usb", busPci = fixture.root / "bus/pci";
    fs::create_directories(busUsb);
    fs::create_directories(busPci);
    const auto devices = fixture.root / "devices";
    auto rootHub = devices / "pci0000:00/usb8";
    auto usbPort = rootHub / "8-1";
    auto ssd = usbPort / "block/sda";
    fs::create_directories(ssd / "sda1");
    fs::create_directory_symlink(busUsb, rootHub / "subsystem");
    write(rootHub / "removable", "unknown");
    write(rootHub / "devnum", "1");
    fs::create_directory_symlink(busUsb, usbPort / "subsystem");
    write(usbPort / "devnum", "2");
    write(ssd / "removable", "0");
    write(ssd / "sda1/partition", "1");
    write(usbPort / "removable", "removable");
    auto dm = devices / "virtual/block/dm-0";
    fs::create_directories(dm / "slaves");
    fs::create_directory_symlink(ssd / "sda1", dm / "slaves/sda1");
    TEST_CHECK(luciole::removableBlockDevice(dm));
    // Fixed-flag USB storage on a port without ACPI metadata reports "unknown"; non-root USB must classify removable.
    write(usbPort / "removable", "unknown");
    TEST_CHECK(luciole::removableBlockDevice(dm));
    // Explicit "fixed" USB device under an "unknown" root hub (devnum=1) must stay non-removable.
    write(usbPort / "removable", "fixed");
    TEST_CHECK(!luciole::removableBlockDevice(dm));
    // A "fixed" device behind a removable external USB hub stays removable.
    auto hubChild = usbPort / "8-1.1/block/sdb";
    fs::create_directories(hubChild);
    fs::create_directory_symlink(busUsb, usbPort / "8-1.1/subsystem");
    write(usbPort / "8-1.1/devnum", "3");
    write(usbPort / "8-1.1/removable", "fixed");
    write(hubChild / "removable", "0");
    write(usbPort / "removable", "removable");
    TEST_CHECK(luciole::removableBlockDevice(hubChild));
    write(usbPort / "removable", "fixed");
    TEST_CHECK(!luciole::removableBlockDevice(hubChild));
    write(ssd / "removable", "1");
    TEST_CHECK(luciole::removableBlockDevice(dm));

    // External PCIe/Thunderbolt port reports removable="removable"; PCI "unknown" stays non-removable.
    auto pcie = devices / "pci0000:00/0000:01:00.0/nvme/nvme0/nvme0n1";
    fs::create_directories(pcie);
    fs::create_directory_symlink(busPci, devices / "pci0000:00/0000:01:00.0/subsystem");
    write(pcie / "removable", "0");
    write(devices / "pci0000:00/0000:01:00.0/removable", "unknown");
    TEST_CHECK(!luciole::removableBlockDevice(pcie));
    write(devices / "pci0000:00/0000:01:00.0/removable", "removable");
    TEST_CHECK(luciole::removableBlockDevice(pcie));

    const auto mmc = devices / "mmc/card/block/mmcblk0";
    fs::create_directories(mmc);
    write(devices / "mmc/card/type", "MMC");
    TEST_CHECK(!luciole::removableBlockDevice(mmc));
    write(devices / "mmc/card/type", "SD");
    TEST_CHECK(luciole::removableBlockDevice(mmc));
    write(devices / "mmc/card/type", "SDcombo");
    TEST_CHECK(luciole::removableBlockDevice(mmc));

    // Cached /proc/self/mountinfo snapshot refreshes when a newly mounted stx_mnt_id appears mid-job.
    auto fdA = luciole::checkedFd(::open(fixture.root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto fdB = luciole::checkedFd(::open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    struct statx stxA{}, stxB{};
    if (::statx(fdA.get(), "", AT_EMPTY_PATH | AT_STATX_DONT_SYNC, STATX_MNT_ID, &stxA) == 0
        && (stxA.stx_mask & STATX_MNT_ID)
        && ::statx(fdB.get(), "", AT_EMPTY_PATH | AT_STATX_DONT_SYNC, STATX_MNT_ID, &stxB) == 0
        && (stxB.stx_mask & STATX_MNT_ID)
        && stxA.stx_mnt_id != stxB.stx_mnt_id) {
      unsigned reads = 0;
      std::string table = std::format("{} 1 0:1001 / /a rw - tmpfs tmpfs rw\n", stxA.stx_mnt_id);
      luciole::transfer::Writeback wb;
      wb.ops.mountinfo = [&] {
        ++reads;
        return table;
      };
      wb.observe(fdA.get(), makedev(0, 1001));
      TEST_CHECK(reads == 1);
      // Second lookup on an already-known mount ID reuses the snapshot without re-reading.
      wb.observe(fdA.get(), makedev(0, 1002));
      TEST_CHECK(reads == 1);
      // A newly appearing mount ID triggers one refresh and aliases subvolumes onto its filesystem dev.
      table += std::format("{} 1 0:2001 / /b rw - btrfs /dev/null rw\n", stxB.stx_mnt_id);
      auto& firstSub = wb.observe(fdB.get(), makedev(0, 2002));
      TEST_CHECK(reads == 2);
      auto& secondSub = wb.observe(fdB.get(), makedev(0, 2003));
      TEST_CHECK(reads == 2 && &firstSub == &secondSub);

      // Network and slow-FUSE mountinfo fixtures select the expected pacing caps without marking them removable.
      // FUSE mounts also default to fdatasync() because Linux FUSE clears page writeback on queueing.
      for (const auto& [fsType, source, expectedLimit, expectDataSync] :
           std::vector<std::tuple<std::string, std::string, std::size_t, bool>>{
               {"nfs", "server:/export", kDefaultPaceLimit, false},
               {"nfs4", "server:/export", kDefaultPaceLimit, false},
               {"smb3", "//server/share", kSmbPaceLimit, false},
               {"cifs", "//server/share", kSmbPaceLimit, false},
               {"fuse.sshfs", "user@host:/dir", kDefaultPaceLimit, true},
               {"fuse.rclone", "test:", kDefaultPaceLimit, true},
               {"fuse.gvfsd-fuse", "gvfsd-fuse", kDefaultPaceLimit, true},
               {"tmpfs", "tmpfs", 0, false},
           }) {
        luciole::transfer::Writeback netWb;
        netWb.ops.mountinfo = [&] {
          return std::format("{} 1 0:3001 / /mnt rw - {} {} rw\n", stxA.stx_mnt_id, fsType, source);
        };
        const auto& vol = netWb.observe(fdA.get(), makedev(0, 3001));
        TEST_CHECK(!vol.removable && vol.paceLimit == expectedLimit && vol.rangeSyncUnsupported == expectDataSync);
      }
      // Block-backed FUSE and external Btrfs subvolumes: removable gets 16 MiB pacing; fixed stays unpaced.
      for (const bool isRemovable : {false, true}) {
        for (const auto& [fsType, expectDataSync] :
             std::vector<std::pair<std::string, bool>>{{"fuseblk", isRemovable}, {"btrfs", false}}) {
          luciole::transfer::Writeback blockWb;
          blockWb.ops.mountinfo = [&] {
            return std::format("{} 1 0:3002 / /media/usb rw - {} /dev/sdb1 rw\n", stxA.stx_mnt_id, fsType);
          };
          blockWb.ops.removable = [isRemovable](int, dev_t) { return isRemovable; };
          const auto& vol = blockWb.observe(fdA.get(), makedev(0, 3003));
          TEST_CHECK(vol.removable == isRemovable);
          TEST_CHECK(vol.paceLimit == (isRemovable ? kDefaultPaceLimit : 0));
          TEST_CHECK(vol.rangeSyncUnsupported == expectDataSync);
        }
      }
    }
  }
  void testMoveAndCopy(Pump& pump) {
    Fixture fixture;
    luciole::TransferService service;
    write(fixture.source("file.txt"), "payload");
    fs::create_directories(fixture.source("folder/sub"));
    write(fixture.source("folder/sub/.hidden"), "nested");
    const bool attributes =
        ::setxattr(fixture.source("folder/sub/.hidden").c_str(), "user.luciole-test", "metadata", 8, 0) == 0;
    fs::create_symlink("../../outside", fixture.source("folder/link"));
    write(fixture.root / "outside", "outside must survive");
    pump.run(
        service, {location(fixture.source("file.txt")), location(fixture.source("folder"))}, fixture.destination(""),
        TransferAction::Move
    );
    TEST_CHECK(service.results().size() == 2 && std::ranges::all_of(service.results(), [](const auto& result) {
                 return result.outcome == TransferOutcome::Moved && !result.error;
               }));
    TEST_CHECK(
        !fs::exists(fixture.source("file.txt"))
        && read(fixture.destination("file.txt")) == "payload"
        && read(fixture.destination("folder/sub/.hidden")) == "nested"
    );
    TEST_CHECK(
        fs::is_symlink(fixture.destination("folder/link")) && read(fixture.root / "outside") == "outside must survive"
    );
    pump.run(service, {location(fixture.destination("folder"))}, fixture.source(""), TransferAction::Copy);
    TEST_CHECK(!service.receipt());
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Copied
        && read(fixture.source("folder/sub/.hidden")) == "nested"
        && fs::read_symlink(fixture.source("folder/link")) == "../../outside"
    );
    if (attributes) {
      char value[16]{};
      TEST_CHECK(
          ::getxattr(fixture.source("folder/sub/.hidden").c_str(), "user.luciole-test", value, sizeof(value)) == 8
          && std::string(value, 8) == "metadata"
      );
    }
    const std::string raw = std::string("raw-") + static_cast<char>(0xff);
    write(fixture.source(raw), "raw filename");
    pump.run(service, {location(fixture.source(raw))}, fixture.destination(""), TransferAction::Copy);
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Copied && read(fixture.destination(raw)) == "raw filename"
    );
    fixture.clean();
  }
  void testParallelFolderCopy(Pump& pump) {
    Fixture fixture;
    luciole::TransferService service;
    const auto tree = fixture.source("tree");
    const std::vector<std::string> folders{"a", "b", "c", "c/deep", "c/deep/deeper"};
    for (const auto& folder : folders) {
      fs::create_directories(tree / folder);
    }
    for (const auto* folder : {"a", "b", "c/deep/deeper"}) {
      const auto path = tree / folder;
      for (int i = 0; i < 50; ++i) {
        write(path / std::format("file-{:02}.txt", i), std::format("{}-{:02}", path.filename().string(), i));
      }
    }
    TEST_CHECK(::chmod((tree / "a/file-00.txt").c_str(), 0640) == 0);
    const bool attributes = ::setxattr((tree / "a/file-00.txt").c_str(), "user.luciole-test", "metadata", 8, 0) == 0;
    fs::create_symlink("a/file-01.txt", tree / "link");
    const timespec times[]{{.tv_sec = 1'000'000'000, .tv_nsec = 0}, {.tv_sec = 1'000'000'000, .tv_nsec = 0}};
    for (const auto& folder : std::views::reverse(folders)) {
      TEST_CHECK(::utimensat(AT_FDCWD, (tree / folder).c_str(), times, 0) == 0);
    }
    TEST_CHECK(::chmod((tree / "b").c_str(), 0555) == 0);

    pump.run(service, {location(tree)}, fixture.destination(""), TransferAction::Copy);
    TEST_CHECK(
        service.results().size() == 1
        && service.results()[0].outcome == TransferOutcome::Copied
        && !service.results()[0].error
    );
    const auto copy = fixture.destination("tree");
    const auto listing = [](const fs::path& root) {
      std::vector<fs::path> paths;
      for (const auto& entry : fs::recursive_directory_iterator(root)) {
        paths.push_back(fs::relative(entry.path(), root));
      }
      std::ranges::sort(paths);
      return paths;
    };
    const auto paths = listing(tree);
    TEST_CHECK(paths.size() == 156 && paths == listing(copy));
    for (const auto& relative : paths) {
      struct stat original{};
      struct stat copied{};
      TEST_CHECK(
          ::lstat((tree / relative).c_str(), &original) == 0 && ::lstat((copy / relative).c_str(), &copied) == 0
      );
      TEST_CHECK((original.st_mode & 07777) == (copied.st_mode & 07777));
      if (S_ISREG(original.st_mode)) {
        TEST_CHECK(read(copy / relative) == read(tree / relative));
      } else if (S_ISDIR(original.st_mode)) {
        TEST_CHECK(copied.st_mtim.tv_sec == 1'000'000'000);
      }
    }
    TEST_CHECK(fs::read_symlink(copy / "link") == "a/file-01.txt");
    if (attributes) {
      char value[16]{};
      TEST_CHECK(
          ::getxattr((copy / "a/file-00.txt").c_str(), "user.luciole-test", value, sizeof(value)) == 8
          && std::string(value, 8) == "metadata"
      );
    }

    // One unreadable file fails its folder; the next item of the same job still copies.
    if (::geteuid() != 0) {
      const auto broken = fixture.source("broken");
      fs::create_directory(broken);
      for (int i = 0; i < 200; ++i) {
        write(broken / std::format("file-{:03}.txt", i), "x");
      }
      TEST_CHECK(::chmod((broken / "file-150.txt").c_str(), 0) == 0);
      const auto second = fixture.destination("second");
      fs::create_directory(second);
      pump.run(service, {location(broken), location(tree)}, second, TransferAction::Copy);
      const auto results = service.results();
      TEST_CHECK(results.size() == 2);
      TEST_CHECK(
          results[0].outcome == TransferOutcome::Failed
          && results[0].error
          && results[0].error->kind == luciole::FileErrorKind::Denied
      );
      TEST_CHECK(!fs::exists(second / "broken"));
      TEST_CHECK(results[1].outcome == TransferOutcome::Copied && read(second / "tree/a/file-02.txt") == "a-02");
    }
    fixture.clean();
  }
  void testGuardsAndRaces(Pump& pump) {
    Fixture fixture;
    luciole::TransferService service;
    fs::create_directories(fixture.source("tree/child"));
    write(fixture.source("tree/file"), "tree");
    fs::create_directory_symlink(fixture.source("tree/child"), fixture.root / "alias");
    pump.run(service, {location(fixture.source("tree"))}, fixture.root / "alias", TransferAction::Copy);
    TEST_CHECK(service.results()[0].outcome == TransferOutcome::Failed && fs::is_empty(fixture.source("tree/child")));
    pump.run(
        service, {location(fixture.source("tree/file")), location(fixture.source("tree"))}, fixture.destination(""),
        TransferAction::Move
    );
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Skipped
        && service.results()[1].outcome == TransferOutcome::Moved
        && read(fixture.destination("tree/file")) == "tree"
    );
    write(fixture.source("race.txt"), "incoming");
    write(fixture.destination("race.txt"), "initial destination");
    int decisions = 0;
    pump.run(
        service, {location(fixture.source("race.txt"))}, fixture.destination(""), TransferAction::Copy,
        [&](const auto&) {
          if (++decisions == 1) {
            write(fixture.root / "replacement", "changed destination");
            fs::rename(fixture.root / "replacement", fixture.destination("race.txt"));
            return TransferConflictChoice::Replace;
          }
          return TransferConflictChoice::Skip;
        }
    );
    TEST_CHECK(
        decisions == 2
        && service.results()[0].outcome == TransferOutcome::Skipped
        && read(fixture.destination("race.txt")) == "changed destination"
    );
    pump.run(
        service, {location(fixture.source("race.txt"))}, fixture.destination(""), TransferAction::Move,
        [&](const auto&) {
          write(fixture.root / "new source", "replaced source");
          fs::rename(fixture.root / "new source", fixture.source("race.txt"));
          return TransferConflictChoice::KeepBoth;
        }
    );
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Failed
        && read(fixture.source("race.txt")) == "replaced source"
        && !fs::exists(fixture.destination("race (1).txt"))
    );
    TEST_CHECK(::mkfifo(fixture.source("pipe").c_str(), 0600) == 0);
    pump.run(
        service, {location(fixture.source("pipe")), location(fixture.source("race.txt"))}, fixture.destination(""),
        TransferAction::Copy, [](const auto&) { return TransferConflictChoice::Skip; }
    );
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Failed
        && service.results()[1].outcome == TransferOutcome::Skipped
    );
    fixture.clean();
  }
  void testCancellationAndNumbering(Pump& pump) {
    Fixture fixture;
    luciole::TransferService service;
    write(fixture.source("same.txt"), "same");
    pump.run(service, {location(fixture.source("same.txt"))}, fixture.source(""), TransferAction::Copy);
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Copied && read(fixture.source("same (1).txt")) == "same"
    );
    const std::string longName(255, 'a');
    write(fixture.source(longName), "long");
    pump.run(service, {location(fixture.source(longName))}, fixture.source(""), TransferAction::Copy);
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Copied
        && read(fixture.source(std::string(251, 'a') + " (1)")) == "long"
    );
    write(fixture.destination("same.txt"), "existing");
    pump.run(
        service, {location(fixture.source("same.txt")), location(fixture.source("same (1).txt"))},
        fixture.destination(""), TransferAction::Move, [](const auto&) { return TransferConflictChoice::Cancel; }
    );
    TEST_CHECK(
        std::ranges::all_of(
            service.results(), [](const auto& item) { return item.outcome == TransferOutcome::Cancelled; }
        )
        && read(fixture.destination("same.txt")) == "existing"
    );
    write(fixture.source("large"), "");
    fs::resize_file(fixture.source("large"), 1024ULL * 1024 * 1024);
    TEST_CHECK(
        service.start({{location(fixture.source("large"))}, location(fixture.destination("")), TransferAction::Copy})
    );
    TEST_CHECK(!service.start({{location(fixture.source("same.txt"))}, location(fixture.destination(""))}));
    pump.until([&] {
      if (service.bytes() != 0) {
        service.cancel();
      }
      return !service.busy();
    });
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Cancelled
        && fs::exists(fixture.source("large"))
        && !fs::exists(fixture.destination("large"))
    );
    fixture.clean();
  }
  void testSymbolicLinkDrops(Pump& pump) {
    Fixture f;
    fs::create_directories(f.source("folder/nested"));
    write(f.source("folder/nested/child"), "inside");
    write(f.source("café.txt"), "source bytes");
    fs::create_symlink("missing", f.source("broken"));
    luciole::TransferService service;
    pump.run(
        service,
        {location(f.source("folder")), location(f.source("folder/nested/child")), location(f.source("café.txt")),
         location(f.source("broken"))},
        f.root / "destination", TransferAction::Link
    );
    TEST_CHECK(service.results().size() == 4 && service.bytes() == 0);
    for (const auto& result : service.results()) {
      TEST_CHECK(result.outcome == TransferOutcome::Linked && result.destination && !result.error);
      TEST_CHECK(fs::read_symlink(*result.destination->nativePath()) == *result.source.nativePath());
    }
    TEST_CHECK(read(f.source("café.txt")) == "source bytes" && read(f.destination("café.txt")) == "source bytes");
    TEST_CHECK(read(f.source("folder/nested/child")) == "inside" && fs::is_symlink(f.destination("folder")));
    TEST_CHECK(fs::is_symlink(f.source("broken")) && fs::is_symlink(f.destination("broken")));
    TEST_CHECK(service.report().contains("Linked"));
    // Collision decisions never merge directories for a symbolic-link operation.
    pump.run(
        service, {location(f.source("folder"))}, f.root / "destination", TransferAction::Link,
        [](const auto& conflict) {
          TEST_CHECK(!conflict.canMerge);
          return TransferConflictChoice::KeepBoth;
        }
    );
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Linked);
    TEST_CHECK(fs::read_symlink(f.destination("folder (1)")) == f.source("folder"));
    fs::remove(f.destination("café.txt"));
    write(f.destination("café.txt"), "old destination");
    pump.run(service, {location(f.source("café.txt"))}, f.root / "destination", TransferAction::Link, [](const auto&) {
      return TransferConflictChoice::Replace;
    });
    TEST_CHECK(
        service.results().front().outcome == TransferOutcome::Linked && fs::is_symlink(f.destination("café.txt"))
    );
    TEST_CHECK(read(f.source("café.txt")) == "source bytes");
    pump.run(service, {location(f.source("café.txt"))}, f.root / "source", TransferAction::Link);
    TEST_CHECK(fs::is_symlink(f.source("café (1).txt")) && read(f.source("café.txt")) == "source bytes");
    // A captured source replaced while a collision is pending is never linked.
    TEST_CHECK(
        service.start({{location(f.source("café.txt"))}, location(f.root / "destination"), TransferAction::Link})
    );
    pump.until([&] { return service.conflict().has_value(); });
    fs::rename(f.source("café.txt"), f.source("original"));
    write(f.source("café.txt"), "replacement");
    TEST_CHECK(service.resolve(service.conflict()->id, TransferConflictChoice::KeepBoth));
    pump.until([&] { return !service.busy(); });
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Failed);
    TEST_CHECK(!fs::exists(f.destination("café (1).txt")) && read(f.source("café.txt")) == "replacement");
    pump.run(service, {location(f.source("folder"))}, f.source("folder/nested"), TransferAction::Link);
    TEST_CHECK(
        service.results().front().outcome == TransferOutcome::Failed && !fs::exists(f.source("folder/nested/folder"))
    );
    f.clean();
  }
} // namespace

int main() {
  return runTransferChecks("Transfer service", [](Pump& pump) {
    testSymbolicLinkDrops(pump);
    testRemovableDevices();
    testProgress(pump);
    testPause(pump);
    testMoveAndCopy(pump);
    testParallelFolderCopy(pump);
    testGuardsAndRaces(pump);
    testCancellationAndNumbering(pump);
  });
}
