#include "fs/posix_fd.h"
#include "fs/removable_block_device.h"
#include "fs/system_mounts.h"
#include "operations/history/copy_receipt.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "transfer_fixture.h"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <linux/mman.h>
#include <memory>
#include <print>
#include <string>
#include <string_view>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace test;

  void testWriteback(Pump& pump) {
    // A short kernel copy followed by EOF must not replace an existing file.
    {
      Fixture f;
      write(f.source("item"), "incoming");
      write(f.destination("item"), "previous");
      bool copied = false;
      luciole::TransferService service(
          {.copyRange = [&](int input, int output, std::size_t) -> ssize_t {
             if (copied) {
               return 0;
             }
             char byte;
             TEST_CHECK(::read(input, &byte, 1) == 1);
             copied = true;
             return ::write(output, &byte, 1);
           },
           .allowClone = false}
      );
      pump.run(service, {location(f.source("item"))}, f.destination(""), TransferAction::Copy, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      TEST_CHECK(copied && service.results().front().outcome == TransferOutcome::Failed);
      TEST_CHECK(read(f.destination("item")) == "previous" && read(f.source("item")) == "incoming");
      f.clean();
    }
    Fixture fixture;
    const auto group = fixture.source("tree"), merged = fixture.destination("tree");
    fs::create_directory(group);
    fs::create_directory(merged);
    write(group / "leaf", "incoming");
    unsigned calls = 0;
    int pinned = -1;
    struct stat pinnedStat{};
    luciole::TransferService failing(
        {.removable = [](int, dev_t) { return true; },
         .sync =
             [&](int fd) {
               ++calls;
               pinned = fd;
               pinnedStat = luciole::statFd(fd);
               luciole::throwErrno(EIO);
             }}
    );
    pump.run(failing, {location(group)}, fixture.destination(""), TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Merge;
    });
    const auto& parent = failing.results().front();
    TEST_CHECK(parent.outcome == TransferOutcome::Partial && parent.error);
    TEST_CHECK(parent.children.size() == 1 && parent.children.front().outcome == TransferOutcome::Partial);
    TEST_CHECK(parent.children.front().destination == location(merged / "leaf"));
    TEST_CHECK(!failing.copyReceipt() && !failing.retryFailed() && calls == 1);
    struct stat afterPinned{};
    TEST_CHECK(::fstat(pinned, &afterPinned) != 0 ? errno == EBADF : !luciole::sameIdentity(pinnedStat, afterPinned));

    write(fixture.source("overwrite"), "new");
    write(fixture.destination("overwrite"), "old");
    write(fixture.source("independent"), "retry this");
    bool injected = false;
    luciole::TransferService replacing(
        {.removable = [](int, dev_t) { return true; },
         .sync =
             [&](int) {
               // The first flush covers the staged file; the second covers the visible name.
               if (!injected && read(fixture.destination("overwrite")) == "new") {
                 injected = true;
                 luciole::throwErrno(ENOSPC);
               }
             }}
    );
    pump.run(
        replacing, {location(fixture.source("overwrite")), location(fixture.source("independent"))},
        fixture.destination(""), TransferAction::Copy, [](const auto&) { return TransferConflictChoice::Replace; }
    );
    TEST_CHECK(replacing.results().front().outcome == TransferOutcome::Partial && replacing.retryable() == 1);
    bool recovered = false;
    for (const auto& item : fs::directory_iterator(fixture.destination(""))) {
      if (item.path().filename().native().starts_with(".luciole-transfer-")) {
        recovered = read(item.path() / "item") == "old"
            && replacing.results().front().error->message.contains(item.path().filename().native());
      }
    }
    TEST_CHECK(recovered && !replacing.copyReceipt());
    TEST_CHECK(!fs::exists(fixture.destination("independent")));
    write(fixture.destination("overwrite"), "kept after failure");
    TEST_CHECK(replacing.retryFailed());
    pump.until([&] {
      TEST_CHECK(!replacing.conflict());
      return !replacing.busy();
    });
    TEST_CHECK(replacing.results().front().outcome == TransferOutcome::Partial);
    TEST_CHECK(read(fixture.destination("overwrite")) == "kept after failure");
    TEST_CHECK(replacing.results().back().outcome == TransferOutcome::Copied);
    TEST_CHECK(read(fixture.destination("independent")) == "retry this");

    unsigned flushes = 0;
    luciole::TransferService cancelled(
        {.removable = [](int, dev_t) { return true; },
         .sync =
             [&](int fd) {
               ++flushes;
               luciole::transfer::synchronize(fd);
             }}
    );
    write(fixture.source("first"), "already published");
    pump.run(
        cancelled, {location(fixture.source("first")), location(fixture.source("overwrite"))}, fixture.destination(""),
        TransferAction::Copy, [](const auto&) { return TransferConflictChoice::Cancel; }
    );
    TEST_CHECK(flushes == 1 && read(fixture.destination("first")) == "already published");
    TEST_CHECK(
        cancelled.results()[0].outcome == TransferOutcome::Copied
        && cancelled.results()[1].outcome == TransferOutcome::Cancelled
    );

    luciole::TransferService fixed(
        {.removable = [](int, dev_t) { return false; }, .sync = [](int) { TEST_CHECK(false); }}
    );
    write(fixture.source("ordinary"), "data");
    pump.run(fixed, {location(fixture.source("ordinary"))}, fixture.destination(""), TransferAction::Copy);
    TEST_CHECK(fixed.results().front().outcome == TransferOutcome::Copied);

    // Fixed-disk replacing copies pay only the pre-exchange flush (1 sync per item, no post-exchange flush).
    {
      Fixture f;
      write(f.source("r1"), "new1");
      write(f.source("r2"), "new2");
      write(f.destination("r1"), "old1");
      write(f.destination("r2"), "old2");
      unsigned syncs = 0;
      luciole::TransferService fixedReplace(
          {.removable = [](int, dev_t) { return false; }, .sync = [&](int) { ++syncs; }}
      );
      pump.run(
          fixedReplace, {location(f.source("r1")), location(f.source("r2"))}, f.destination(""), TransferAction::Copy,
          [](const auto&) { return TransferConflictChoice::Replace; }
      );
      TEST_CHECK(syncs == 2 && fixedReplace.results()[0].outcome == TransferOutcome::Copied);
      TEST_CHECK(fixedReplace.results()[1].outcome == TransferOutcome::Copied);
      pump.cleanup(fixedReplace);
    }

    // Same-filesystem Move+Replace of two items on removable media with history batches into one terminal flush.
    {
      Fixture f;
      write(f.source("m1"), "new1");
      write(f.source("m2"), "new2");
      write(f.destination("m1"), "old1");
      write(f.destination("m2"), "old2");
      unsigned syncs = 0;
      luciole::TransferService exchangeMove(
          {.removable = [](int, dev_t) { return true; }, .sync = [&](int) { ++syncs; }}
      );
      pump.run(
          exchangeMove, {location(f.source("m1")), location(f.source("m2"))}, f.destination(""), TransferAction::Move,
          [](const auto&) { return TransferConflictChoice::Replace; }
      );
      TEST_CHECK(syncs == 1 && exchangeMove.receipt());
      TEST_CHECK(
          exchangeMove.results()[0].outcome == TransferOutcome::Moved
          && exchangeMove.results()[1].outcome == TransferOutcome::Moved
      );
    }

    // Failing that terminal flush marks exchanged moves Partial without arming history and retains displaced data.
    {
      Fixture f;
      write(f.source("m1"), "new1");
      write(f.destination("m1"), "old1");
      unsigned syncs = 0;
      luciole::TransferService failingExchange(
          {.removable = [](int, dev_t) { return true; },
           .sync =
               [&](int) {
                 ++syncs;
                 luciole::throwErrno(EIO);
               }}
      );
      pump.run(failingExchange, {location(f.source("m1"))}, f.destination(""), TransferAction::Move, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      TEST_CHECK(syncs == 1 && !failingExchange.receipt() && !failingExchange.retryable());
      TEST_CHECK(
          failingExchange.results()[0].outcome == TransferOutcome::Partial && failingExchange.results()[0].error
      );
      TEST_CHECK(failingExchange.results()[0].error->message.contains("Retained item for inspection"));
    }

    // Deferred writeback failure updates parent error on already-Partial Copy merges (skipped and cancelled siblings).
    for (const auto choice : {TransferConflictChoice::Skip, TransferConflictChoice::Cancel}) {
      Fixture f;
      fs::create_directory(f.source("tree"));
      fs::create_directory(f.destination("tree"));
      write(f.source("tree/a"), "copied");
      write(f.source("tree/b"), "conflict");
      write(f.destination("tree/b"), "existing");
      luciole::TransferService partialMerge(
          {.removable = [](int, dev_t) { return true; }, .sync = [](int) { luciole::throwErrno(EIO); }}
      );
      pump.run(partialMerge, {location(f.source("tree"))}, f.destination(""), TransferAction::Copy, [&](const auto& c) {
        return c.canMerge ? TransferConflictChoice::Merge : choice;
      });
      const auto& root = partialMerge.results().front();
      TEST_CHECK(root.outcome == TransferOutcome::Partial && root.error);
      TEST_CHECK(root.children[0].outcome == TransferOutcome::Partial && root.children[0].error);
      TEST_CHECK(root.error->message.contains(root.children[0].error->message));
      TEST_CHECK(root.error->kind != luciole::FileErrorKind::Cancelled);
    }

    // Writeback::finish() clears TransferFlush::Final back to TransferFlush::None before returning.
    {
      Fixture f;
      auto dir = luciole::checkedFd(::open(f.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      luciole::transfer::Writeback wb;
      std::vector<luciole::TransferFlush> transitions;
      wb.ops.removable = [](int, dev_t) { return true; };
      wb.ops.sync = [](int) {};
      wb.phase = [&](luciole::TransferFlush p) { transitions.push_back(p); };
      auto& vol = wb.observe(dir.get(), luciole::statFd(dir.get()).st_dev);
      luciole::TransferResult r{location(f.source("x")), TransferOutcome::Copied};
      wb.published(vol, r);
      TEST_CHECK(!wb.finish());
      TEST_CHECK(
          transitions.size() == 2
          && transitions[0] == luciole::TransferFlush::Final
          && transitions[1] == luciole::TransferFlush::None
      );
    }

    // A retry failure in openTransferMounts() preserves errors on nested terminal Partial sub-merges.
    {
      Fixture f;
      fs::create_directories(f.source("tree/a_partial"));
      fs::create_directories(f.destination("tree/a_partial"));
      fs::create_directories(f.source("tree/b_retry"));
      fs::create_directories(f.destination("tree/b_retry"));
      write(f.source("tree/a_partial/leaf"), "new");
      write(f.destination("tree/a_partial/leaf"), "old");
      write(f.source("tree/b_retry/leaf"), "retry");
      unsigned syncs = 0;
      luciole::TransferService mixed(
          {.removable = [](int, dev_t) { return true; },
           .sync =
               [&](int) {
                 if (++syncs == 2) {
                   luciole::throwErrno(ENOSPC);
                 }
               }}
      );
      pump.run(mixed, {location(f.source("tree"))}, f.destination(""), TransferAction::Copy, [](const auto& conflict) {
        return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
      });
      TEST_CHECK(mixed.retryable() == 1);
      const auto& subPartialBefore = mixed.results()[0].children[0];
      TEST_CHECK(subPartialBefore.outcome == TransferOutcome::Partial && subPartialBefore.error);
      TEST_CHECK(
          subPartialBefore.children[0].outcome == TransferOutcome::Partial && !subPartialBefore.children[0].retryable
      );
      const auto preserved = subPartialBefore.error->message;

      const auto savedMounts = luciole::knownNativeMounts();
      luciole::publishNativeMounts(
          {{.path = f.destination("").native(),
            .source = "server:/export",
            .type = "nfs4",
            .options = "x-systemd.automount",
            .automount = true}}
      );
      TEST_CHECK(mixed.retryFailed());
      pump.until([&] { return !mixed.busy(); });
      luciole::publishNativeMounts(savedMounts);

      const auto& subPartialAfter = mixed.results()[0].children[0];
      const auto& subRetryAfter = mixed.results()[0].children[1];
      TEST_CHECK(subPartialAfter.outcome == TransferOutcome::Partial && subPartialAfter.error);
      TEST_CHECK(subPartialAfter.error->message == preserved);
      TEST_CHECK(subRetryAfter.children[0].outcome == TransferOutcome::Failed);
    }

    // A failure on the post-cleanup final flush after a removable replacement is reported instead of swallowed.
    {
      Fixture f;
      write(f.source("rep"), "new");
      write(f.destination("rep"), "old");
      unsigned syncs = 0;
      luciole::TransferService cleanupFail(
          {.removable = [](int, dev_t) { return true; },
           .sync =
               [&](int) {
                 if (++syncs == 3) {
                   luciole::throwErrno(EIO);
                 }
               }}
      );
      pump.run(cleanupFail, {location(f.source("rep"))}, f.destination(""), TransferAction::Copy, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      TEST_CHECK(syncs == 3 && cleanupFail.results()[0].outcome == TransferOutcome::Partial);
      TEST_CHECK(cleanupFail.results()[0].error && !cleanupFail.copyReceipt() && !cleanupFail.retryable());
    }

    // OperationHistory mode also suppresses Undo capture when the final removable writeback fails.
    {
      Fixture f;
      write(f.source("hist"), "data");
      luciole::TransferService opHist(
          {.removable = [](int, dev_t) { return true; }, .sync = [](int) { luciole::throwErrno(EIO); }}
      );
      opHist.useOperationHistory();
      pump.run(opHist, {location(f.source("hist"))}, f.destination(""), TransferAction::Copy);
      TEST_CHECK(opHist.results()[0].outcome == TransferOutcome::Partial && opHist.results()[0].error);
      TEST_CHECK(!opHist.copyReceipt() && !opHist.receipt() && !opHist.retryable());
    }

    // Real default syncfs() path leaves zero dirty or writeback pages on disk at completion.
    {
      const std::string diskParent = ::access("/var/tmp", W_OK) == 0 ? "/var/tmp" : fixtureParent;
      Fixture src;
      Fixture dst(diskParent);
      const std::string payload(2 * 1024 * 1024, 'Z');
      write(src.source("flush.bin"), payload);
      luciole::TransferService realSync({.removable = [](int, dev_t) { return true; }});
      pump.run(realSync, {location(src.source("flush.bin"))}, dst.destination(""), TransferAction::Copy);
      TEST_CHECK(realSync.results()[0].outcome == TransferOutcome::Copied && !realSync.results()[0].error);
      const auto output = dst.destination("flush.bin");
      TEST_CHECK(fs::file_size(output) == payload.size());
#ifdef SYS_cachestat
      const auto fd = luciole::checkedFd(::open(output.c_str(), O_RDONLY | O_CLOEXEC));
      struct cachestat_range range{0, 0};
      struct cachestat stats{};
      if (::syscall(SYS_cachestat, fd.get(), &range, &stats, 0) == 0) {
        TEST_CHECK(stats.nr_dirty == 0 && stats.nr_writeback == 0);
      } else {
        TEST_CHECK(errno == ENOSYS || errno == EPERM);
      }
#endif
    }
    drainHistoryCleanup();
    (void)luciole::CopyReceipt::takeCleanupErrors();
  }
  void testRcloneConflict(const fs::path& destination, const luciole::transfer::WritebackOps& ops) {
    Fixture fixture;
    write(fixture.source("race"), "incoming");
    const auto source = location(fixture.source("race"));
    const auto input = luciole::transfer::directory(AT_FDCWD, fixture.source(""));
    const auto output = luciole::transfer::directory(AT_FDCWD, destination);
    auto binding = std::make_shared<const luciole::transfer::Destination>(
        luciole::transfer::Destination{location(destination), luciole::statFd(output.get()), {}}
    );
    luciole::transfer::Node node(
        {0,
         source,
         {},
         "race",
         luciole::transfer::info(input.get(), "race"),
         fixture.source("").native(),
         luciole::statFd(input.get())},
        binding, luciole::TransferResult(source)
    );
    std::atomic<std::uint64_t> bytes{0};
    luciole::transfer::Work work({}, bytes, [](const auto&, const auto&, const auto&, const auto&, bool forced) {
      TEST_CHECK(forced);
      return TransferConflictChoice::KeepBoth;
    });
    work.writeback.ops = ops;
    // A competing file appears between the vacancy check and openat(). Cancel after writing the numbered copy.
    work.nameObserver = [&](const auto&) {
      if (!fs::exists(destination / "race")) {
        write(destination / "race", "other writer");
      }
    };
    work.fileObserver = [&] { work.token.cancel(); };
    luciole::transfer::execute(node, TransferAction::Copy, work, false);
    TEST_CHECK(node.result.outcome == TransferOutcome::Partial && !node.result.retryable);
    TEST_CHECK(node.result.error && node.result.error->kind == luciole::FileErrorKind::Cancelled);
    TEST_CHECK(node.result.destination == location(destination / "race (1)"));
    TEST_CHECK(read(destination / "race") == "other writer" && read(destination / "race (1)") == "incoming");
  }
  void testRcloneCopies(Pump& pump, const fs::path& destination, luciole::transfer::WritebackOps ops) {
    Fixture source;
    const auto input = source.source("Replays"), output = destination / "Replays";
    fs::create_directories(input / "nested/empty");
    write(input / "nested/data", "payload");
    write(input / "clip", "original");
    luciole::TransferService service(ops);
    service.useOperationHistory();
    pump.run(service, {location(input)}, destination, TransferAction::Copy);
    if (service.results().front().error) {
      std::println(stderr, "{}", service.report());
    }
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Copied && !service.results().front().error);
    TEST_CHECK(service.results().front().destination == location(output) && !service.copyReceipt());
    TEST_CHECK(read(output / "nested/data") == "payload" && fs::is_empty(output / "nested/empty"));

    write(input / "clip", "incoming");
    pump.run(service, {location(input / "clip")}, output, TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Replace;
    });
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Failed && read(output / "clip") == "original");
    pump.run(service, {location(input / "clip")}, output, TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::KeepBoth;
    });
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Copied);
    TEST_CHECK(read(output / "clip (1)") == "incoming" && read(output / "clip") == "original");
    write(input / "extra", "added");
    pump.run(service, {location(input)}, destination, TransferAction::Copy, [](const auto& conflict) {
      return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Skip;
    });
    TEST_CHECK(read(output / "extra") == "added" && read(output / "clip") == "original");
    write(source.source("move"), "keep");
    pump.run(service, {location(source.source("move"))}, destination, TransferAction::Move);
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Failed);
    TEST_CHECK(read(source.source("move")) == "keep" && !fs::exists(destination / "move"));
    testRcloneConflict(destination, ops);

    // A close failure after exclusive creation must identify the public output and never retry over it.
    ops.closeFd = [](luciole::Fd& file) {
      TEST_CHECK(file.close() == 0);
      errno = EIO;
      return -1;
    };
    luciole::TransferService failing(ops);
    pump.run(failing, {location(source.source("move"))}, destination, TransferAction::Copy);
    const auto& result = failing.results().front();
    TEST_CHECK(result.outcome == TransferOutcome::Partial && result.error && !failing.retryable());
    TEST_CHECK(result.destination == location(destination / "move") && read(source.source("move")) == "keep");
    TEST_CHECK(result.error->message.contains(result.destination->uri()));
    for (const auto& entry : fs::recursive_directory_iterator(destination)) {
      TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-transfer-"));
    }
  }
  // Merging folders with nothing to move writes only to the source drive, by removing the source.
  void testEmptyMerge(Pump& pump) {
    Fixture fixture;
    fs::create_directories(fixture.source("tree/empty"));
    fs::create_directories(fixture.destination("tree/empty"));
    unsigned syncs = 0;
    luciole::TransferService service(
        {.removable = [](int, dev_t) { return true; },
         .sync =
             [&](int fd) {
               ++syncs;
               luciole::transfer::synchronize(fd);
             }}
    );
    pump.run(
        service, {location(fixture.source("tree"))}, fixture.destination(""), TransferAction::Move,
        [](const auto&) { return TransferConflictChoice::Merge; }
    );
    const auto& result = service.results().front();
    TEST_CHECK(!fs::exists(fixture.source("tree")) && fs::exists(fixture.destination("tree/empty")));
    TEST_CHECK(result.outcome == TransferOutcome::Moved && !result.error);
    TEST_CHECK(syncs > 0);
  }
  void testRcloneMount(Pump& pump) {
    Fixture target;
    struct statx mount{};
    if (::statx(AT_FDCWD, target.root.c_str(), AT_STATX_DONT_SYNC, STATX_MNT_ID, &mount) == 0
        && (mount.stx_mask & STATX_MNT_ID)) {
      testRcloneCopies(pump, target.destination(""), {.mountinfo = [&] {
                         return std::format("{} 1 0:3001 / /mnt rw - fuse.rclone test: rw\n", mount.stx_mnt_id);
                       }});
    }
  }
  void testWritebackAcrossMounts(Pump& pump) {
    Fixture fixture;
    const auto tree = fixture.source("tree"), target = fixture.destination("tree");
    for (const auto* branch : {"a", "b"}) {
      fs::create_directories(tree / branch);
      fs::create_directories(target / branch);
      write(tree / branch / "leaf", branch);
      TEST_CHECK(::mount("tmpfs", (target / branch).c_str(), "tmpfs", 0, "size=4M") == 0);
    }
    struct stat failingMount{};
    TEST_CHECK(::stat((target / "a").c_str(), &failingMount) == 0);
    unsigned failed = 0, succeeded = 0;
    luciole::TransferService service(
        {.removable = [](int, dev_t) { return true; },
         .sync =
             [&](int fd) {
               if (luciole::statFd(fd).st_dev == failingMount.st_dev) {
                 ++failed;
                 luciole::throwErrno(EIO);
               }
               ++succeeded;
               luciole::transfer::synchronize(fd);
             }}
    );
    pump.run(service, {location(tree)}, fixture.destination(""), TransferAction::Move, [](const auto&) {
      return TransferConflictChoice::Merge;
    });
    const auto& root = service.results().front();
    TEST_CHECK(root.outcome == TransferOutcome::Partial && !service.receipt());
    TEST_CHECK(
        root.children[0].outcome == TransferOutcome::Partial && root.children[1].outcome == TransferOutcome::Moved
    );
    TEST_CHECK(read(tree / "a/leaf") == "a" && !fs::exists(tree / "b"));
    TEST_CHECK(read(target / "a/leaf") == "a" && read(target / "b/leaf") == "b");
    TEST_CHECK(failed == 1 && succeeded > 0 && !service.retryable());
    for (const auto* branch : {"a", "b"}) {
      TEST_CHECK(::umount((target / branch).c_str()) == 0);
    }

    // A writeback failure on the parent mount must not block merging into a healthy child mount.
    {
      Fixture parentFail;
      const auto srcTree = parentFail.source("tree"), dstTree = parentFail.destination("tree");
      fs::create_directories(srcTree / "b");
      fs::create_directories(dstTree / "b");
      TEST_CHECK(::mount("tmpfs", dstTree.c_str(), "tmpfs", 0, "size=4M") == 0);
      fs::create_directory(dstTree / "b");
      TEST_CHECK(::mount("tmpfs", (dstTree / "b").c_str(), "tmpfs", 0, "size=4M") == 0);
      write(srcTree / "a_parent", "parent-fail");
      write(dstTree / "a_parent", "old-parent");
      write(srcTree / "b/leaf", "healthy-child");
      struct stat parentMount{};
      TEST_CHECK(::stat(dstTree.c_str(), &parentMount) == 0);
      unsigned parentCalls = 0;
      luciole::TransferService svc(
          {.removable = [](int, dev_t) { return true; },
           .sync =
               [&](int fd) {
                 if (luciole::statFd(fd).st_dev == parentMount.st_dev && ++parentCalls == 2) {
                   luciole::throwErrno(EIO);
                 }
                 luciole::transfer::synchronize(fd);
               }}
      );
      pump.run(svc, {location(srcTree)}, parentFail.destination(""), TransferAction::Move, [](const auto& conflict) {
        return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
      });
      const auto& rootResult = svc.results().front();
      TEST_CHECK(rootResult.outcome == TransferOutcome::Partial);
      TEST_CHECK(rootResult.children[0].outcome == TransferOutcome::Partial);
      TEST_CHECK(rootResult.children[1].outcome == TransferOutcome::Moved);
      TEST_CHECK(read(dstTree / "b/leaf") == "healthy-child" && !fs::exists(srcTree / "b"));
      TEST_CHECK(::umount((dstTree / "b").c_str()) == 0);
      TEST_CHECK(::umount(dstTree.c_str()) == 0);
    }

    // Cross-filesystem fixed-disk Move+Replace batches source-deletion syncs rather than flushing post-exchange per
    // item.
    {
      Fixture cross;
      TEST_CHECK(::mount("tmpfs", cross.source("").c_str(), "tmpfs", 0, "size=4M") == 0);
      TEST_CHECK(::mount("tmpfs", cross.destination("").c_str(), "tmpfs", 0, "size=4M") == 0);
      write(cross.source("f1"), "new1");
      write(cross.source("f2"), "new2");
      write(cross.destination("f1"), "old1");
      write(cross.destination("f2"), "old2");
      unsigned syncs = 0;
      luciole::TransferService svc(
          {.removable = [](int, dev_t) { return false; },
           .sync =
               [&](int fd) {
                 ++syncs;
                 luciole::transfer::synchronize(fd);
               }}
      );
      pump.run(
          svc, {location(cross.source("f1")), location(cross.source("f2"))}, cross.destination(""),
          TransferAction::Move, [](const auto&) { return TransferConflictChoice::Replace; }
      );
      // 2 pre-exchange flushes + 1 batched flushMoves() sync before deleting both sources (not 5).
      TEST_CHECK(syncs == 3);
      TEST_CHECK(
          svc.results()[0].outcome == TransferOutcome::Moved && svc.results()[1].outcome == TransferOutcome::Moved
      );
      svc.takeReceipt().reset();
      drainHistoryCleanup();
      TEST_CHECK(::umount(cross.destination("").c_str()) == 0);
      TEST_CHECK(::umount(cross.source("").c_str()) == 0);
    }

    // Mid-job newly mounted filesystem refreshes the cached /proc/self/mountinfo snapshot in a real mount namespace.
    {
      Fixture midJob;
      const auto first = midJob.destination("first"), second = midJob.destination("second");
      fs::create_directory(first);
      fs::create_directory(second);
      TEST_CHECK(::mount("tmpfs", first.c_str(), "tmpfs", 0, "size=4M") == 0);
      auto fd1 = luciole::checkedFd(::open(first.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      luciole::transfer::Writeback wb;
      unsigned reads = 0;
      wb.ops.mountinfo = [&] {
        ++reads;
        std::ifstream mounts("/proc/self/mountinfo");
        std::ostringstream contents;
        contents << mounts.rdbuf();
        return std::move(contents).str();
      };
      wb.observe(fd1.get(), luciole::statFd(fd1.get()).st_dev);
      TEST_CHECK(reads == 1);
      TEST_CHECK(::mount("tmpfs", second.c_str(), "tmpfs", 0, "size=4M") == 0);
      auto fd2 = luciole::checkedFd(::open(second.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      wb.observe(fd2.get(), luciole::statFd(fd2.get()).st_dev);
      TEST_CHECK(reads == 2);
      fd2 = {};
      fd1 = {};
      TEST_CHECK(::umount(second.c_str()) == 0);
      TEST_CHECK(::umount(first.c_str()) == 0);
    }

    // Mount crossing during a merge: fixed branch stays unpaced while paced branch paces its >= 1 MiB file.
    {
      Fixture cross;
      const auto srcTree = cross.source("tree"), dstTree = cross.destination("tree");
      for (const auto* branch : {"fixed", "paced"}) {
        fs::create_directories(srcTree / branch);
        fs::create_directories(dstTree / branch);
        TEST_CHECK(::mount("tmpfs", (dstTree / branch).c_str(), "tmpfs", 0, "size=8M") == 0);
        write(srcTree / branch / "big.bin", patternedBytes(2 * 1024 * 1024 + 32 * 1024));
      }
      struct stat pacedStat{};
      TEST_CHECK(::stat((dstTree / "paced").c_str(), &pacedStat) == 0);
      unsigned rangeCalls = 0, fixedRangeCalls = 0;
      luciole::TransferService svc(
          {.removable = [](int, dev_t) { return false; },
           .paceLimit = [&](int, dev_t dev) -> std::size_t {
             return dev == pacedStat.st_dev ? luciole::transfer::kDefaultPaceLimit : 0;
           },
           .syncRange =
               [&](int fd, std::uint64_t offset, std::uint64_t length) {
                 if (luciole::statFd(fd).st_dev == pacedStat.st_dev) {
                   ++rangeCalls;
                 } else {
                   ++fixedRangeCalls;
                 }
                 return ::sync_file_range(
                     fd, static_cast<off_t>(offset), static_cast<off_t>(length),
                     SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER
                 );
               }}
      );
      pump.run(svc, {location(srcTree)}, cross.destination(""), TransferAction::Copy, [](const auto&) {
        return TransferConflictChoice::Merge;
      });
      TEST_CHECK(svc.results()[0].outcome == TransferOutcome::Copied);
      TEST_CHECK(rangeCalls >= 2 && fixedRangeCalls == 0);
      svc.takeCopyReceipt().reset();
      drainHistoryCleanup();
      for (const auto* branch : {"fixed", "paced"}) {
        TEST_CHECK(::umount((dstTree / branch).c_str()) == 0);
      }
    }
  }
} // namespace

int main(int argc, char** argv) {
  if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--writeback-mounts") {
    if (const auto done = enterMountNamespace(argc == 3 && std::string_view(argv[2]) == "--in-mount-ns", argv)) {
      return *done;
    }
    return runTransferChecks("Transfer writeback across mounts", testWritebackAcrossMounts);
  }
  if (argc == 3 && std::string_view(argv[1]) == "--rclone-filesystem") {
    TEST_CHECK(fs::is_directory(argv[2]) && fs::is_empty(argv[2]));
    return runTransferChecks("rclone filesystem", [&](Pump& pump) { testRcloneCopies(pump, argv[2], {}); });
  }
  TEST_CHECK(argc == 1);
  return runTransferChecks("Transfer writeback", [](Pump& pump) {
    testRcloneMount(pump);
    testEmptyMerge(pump);
    testWriteback(pump);
  });
}
