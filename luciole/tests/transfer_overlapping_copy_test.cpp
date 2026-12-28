#include "fs/cancel_token.h"
#include "fs/posix_fd.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_revisions.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "timestamp_fixture.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <print>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace test;

  void testOverlappingCopies(Pump& pump) {
    for (int original = 0; original < 3; ++original) {
      for (const bool finishUndone : {false, true}) {
        Fixture f;
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        if (original == 2) {
          fs::create_directories(f.destination("tree/old"));
          write(f.destination("tree/old/item"), "original");
        } else if (original == 1) {
          write(f.destination("tree"), "original");
        }
        if (original) {
          fs::create_hard_link(
              original == 2 ? f.destination("tree/old/item") : f.destination("tree"), f.root / "alias"
          );
        }
        struct stat before{};
        if (original) {
          TEST_CHECK(::lstat(f.destination("tree").c_str(), &before) == 0);
        }
        pump.run(service, sources, f.destination(""), TransferAction::Copy, [&](const auto& c) {
          return c.canMerge && c.source != sources.front() ? TransferConflictChoice::Merge
                                                           : TransferConflictChoice::Replace;
        });
        TEST_CHECK(service.copyReceipt() && service.copyReceipt()->size() == 1);
        TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& r) { return !r.error; }));
        const auto tree = f.destination("tree");
        const auto inode = luciole::transfer::info(AT_FDCWD, tree.native());
        for (int cycle = 0; cycle < 3; ++cycle) {
          TEST_CHECK(read(tree / "sub/item") == "third" && read(tree / "sub/keep") == "untouched");
          TEST_CHECK(
              read(tree / "sub/becomes-file") == "new file" && read(tree / "sub/becomes-folder/new") == "new folder"
          );
          TEST_CHECK(read(tree / "sub/.hidden") == "hidden" && fs::is_empty(tree / "sub/empty"));
          TEST_CHECK(read(tree / "sub/fresh/data") == "fresh data" && read(tree / "sub/fresh/added") == "added data");
          TEST_CHECK(fs::read_symlink(tree / "sub/link") == "missing-second");
          TEST_CHECK(read(tree / "sub" / (std::string("raw-") + static_cast<char>(0xff))) == "raw name");
          for (const auto& entry : fs::recursive_directory_iterator(tree)) {
            TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
          }
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
          if (original) {
            TEST_CHECK(luciole::sameIdentity(before, luciole::transfer::info(AT_FDCWD, tree.native())));
            TEST_CHECK(fs::equivalent(original == 2 ? tree / "old/item" : tree, f.root / "alias"));
          } else {
            TEST_CHECK(!fs::exists(tree));
          }
          write(f.destination("later-sibling"), "outside edit");
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(
              service.copyReceipt() && luciole::sameIdentity(inode, luciole::transfer::info(AT_FDCWD, tree.native()))
          );
          TEST_CHECK(read(f.destination("later-sibling")) == "outside edit");
        }
        if (finishUndone) {
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
        }
        dropTransferHistory(pump, service);
        TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
        TEST_CHECK(read(f.source("one/tree/sub/item")) == "first" && read(f.source("two/tree/sub/item")) == "second");
        TEST_CHECK(read(f.source("three/tree/sub/item")) == "third");
        for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
          TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
        }
      }
    }
  }
  void testOverlappingCopyGuards(Pump& pump) {
    for (int change = 0; change < 6; ++change) {
      Fixture f;
      {
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        pump.run(service, sources, f.destination(""), TransferAction::Copy, [](const auto& c) {
          return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        });
        TEST_CHECK(service.copyReceipt());
        const auto tree = f.destination("tree");
        if (change == 0) {
          const auto stamp = luciole::transfer::info(AT_FDCWD, (tree / "sub/keep").native());
          write(tree / "sub/keep", "corrupted");
          test::restoreTimesAfterEdit(tree / "sub/keep", stamp);
        } else if (change == 1) {
          write(tree / "sub/extra", "user addition");
        } else if (change == 2) {
          fs::rename(tree / "sub", tree / "held");
          fs::create_directory_symlink(tree / "held", tree / "sub");
        } else if (change == 3) {
          TEST_CHECK(::chmod((tree / "sub").c_str(), 0700) == 0);
        } else {
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
          if (change == 4) {
            write(tree, "occupied");
            auto retry = service.copyReceipt();
            pump.replayCopy(service, retry);
            TEST_CHECK(!service.historyRetired() && read(tree) == "occupied");
            TEST_CHECK(
                service.results().front().error
                && service.results().front().error->kind == luciole::FileErrorKind::Exists
            );
            TEST_CHECK(fs::remove(tree));
            pump.replayCopy(service, retry);
            retry.reset();
            TEST_CHECK(service.copyReceipt() && read(tree / "sub/item") == "third");
            dropTransferHistory(pump, service);
            TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
            continue;
          }
          const auto retained = *service.results().front().destination->nativePath();
          write(fs::path(retained) / "sub/item", "retained edit");
        }
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(!service.copyReceipt() && service.historyRetired());
        if (change < 4) {
          TEST_CHECK(read(tree / "sub/item") == "third");
        } else {
          TEST_CHECK(!fs::exists(tree));
        }
        TEST_CHECK(read(f.source("one/tree/sub/item")) == "first");
      }
      drainHistoryCleanup();
      (void)luciole::CopyReceipt::takeCleanupErrors();
    }
  }
  void testChangedOverlapDuringTransfer(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move}) {
      for (const bool addEntry : {false, true}) {
        Fixture f;
        {
          luciole::TransferService service;
          const auto sources = overlappingCopies(f);
          bool changed = false;
          pump.run(service, sources, f.destination(""), action, [&](const auto& c) {
            if (!c.canMerge && !changed) {
              write(f.destination(addEntry ? "tree/sub/extra" : "tree/sub/keep"), "outside edit");
              changed = true;
            }
            return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
          });
          TEST_CHECK(changed && !hasTransferHistory(service, action));
          TEST_CHECK(read(f.destination(addEntry ? "tree/sub/extra" : "tree/sub/keep")) == "outside edit");
          TEST_CHECK(read(f.destination("tree/sub/item")) == "third");
          TEST_CHECK(service.report().contains(".luciole-create-"));
          if (action == TransferAction::Copy) {
            TEST_CHECK(read(f.source("one/tree/sub/item")) == "first");
          }
        }
        drainHistoryCleanup();
        TEST_CHECK(!luciole::CopyReceipt::takeCleanupErrors().empty());
      }
    }
  }
  void testCopyReplacedAncestor(Pump& pump) {
    for (int original = 0; original < 3; ++original) {
      for (const bool finishUndone : {false, true}) {
        Fixture f;
        luciole::TransferService service;
        auto sources = overlappingCopies(f);
        if (original == 1) {
          write(f.destination("tree"), "original");
        }
        if (original == 2) {
          fs::create_directories(f.destination("tree/old"));
          write(f.destination("tree/old/item"), "original");
        }
        if (original) {
          fs::create_hard_link(
              original == 2 ? f.destination("tree/old/item") : f.destination("tree"), f.root / "alias"
          );
        }
        pump.run(service, sources, f.destination(""), TransferAction::Copy, [&](const auto& c) {
          return c.source == sources.front() || c.source == sources.back() || !c.canMerge
              ? TransferConflictChoice::Replace
              : TransferConflictChoice::Merge;
        });
        if (!service.copyReceipt()) {
          std::println(stderr, "{}", service.report());
        }
        TEST_CHECK(service.copyReceipt() && service.copyReceipt()->size() == 1);
        const auto final = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
        for (int cycle = 0; cycle < 3; ++cycle) {
          TEST_CHECK(read(f.destination("tree/sub/item")) == "third");
          TEST_CHECK(!fs::exists(f.destination("tree/sub/keep")) && !fs::exists(f.destination("tree/sub/fresh/data")));
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
          if (original) {
            TEST_CHECK(
                fs::equivalent(original == 2 ? f.destination("tree/old/item") : f.destination("tree"), f.root / "alias")
            );
          } else {
            TEST_CHECK(!fs::exists(f.destination("tree")));
          }
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(
              service.copyReceipt()
              && luciole::sameIdentity(final, luciole::transfer::info(AT_FDCWD, f.destination("tree").native()))
          );
        }
        if (finishUndone) {
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
        }
        dropTransferHistory(pump, service);
        TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
        TEST_CHECK(read(f.source("one/tree/sub/item")) == "first" && read(f.source("two/tree/sub/item")) == "second");
        for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
          TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
        }
      }
    }
  }
  void testCopyIntoExistingAncestor(Pump& pump) {
    for (const bool file : {false, true}) {
      for (const bool checkpoint : {false, true}) {
        for (const bool finishUndone : {false, true}) {
          Fixture f;
          luciole::TransferService service;
          auto sources = overlappingCopies(f);
          fs::create_directories(f.destination("tree/sub"));
          write(f.destination("tree/sub/item"), "original item");
          write(f.destination("tree/keep-original"), "original keep");
          fs::create_symlink("original-missing", f.destination("tree/original-link"));
          fs::create_hard_link(f.destination("tree/sub/item"), f.root / "alias");
          const auto before = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
          const auto sub = luciole::transfer::info(AT_FDCWD, f.destination("tree/sub").native());
          if (file) {
            fs::remove_all(f.source("three/tree"));
            write(f.source("three/tree"), "final file");
          }
          const auto parentReplacement = sources.back();
          if (checkpoint) {
            fs::create_directories(f.source("four/tree"));
            write(f.source("four/tree/final"), "final checkpoint");
            sources.push_back(location(f.source("four/tree")));
          }
          pump.run(service, sources, f.destination(""), TransferAction::Copy, [&](const auto& c) {
            if (c.source == parentReplacement) {
              write(f.destination("tree/keep-original"), "outside edit");
              write(f.destination("tree/user-added"), "user addition");
            }
            return c.source == parentReplacement || c.source == sources.back() || !c.canMerge
                ? TransferConflictChoice::Replace
                : TransferConflictChoice::Merge;
          });
          if (!service.copyReceipt()) {
            std::println(stderr, "{}", service.report());
          }
          TEST_CHECK(service.copyReceipt() && service.copyReceipt()->size() == 1);
          const auto after = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
          for (int cycle = 0; cycle < 3; ++cycle) {
            TEST_CHECK(
                checkpoint ? read(f.destination("tree/final")) == "final checkpoint"
                    : file ? read(f.destination("tree")) == "final file"
                           : read(f.destination("tree/sub/item")) == "third"
            );
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(
                service.copyReceipt()
                && luciole::sameIdentity(before, luciole::transfer::info(AT_FDCWD, f.destination("tree").native()))
            );
            TEST_CHECK(
                luciole::sameIdentity(sub, luciole::transfer::info(AT_FDCWD, f.destination("tree/sub").native()))
            );
            TEST_CHECK(fs::equivalent(f.destination("tree/sub/item"), f.root / "alias"));
            TEST_CHECK(read(f.destination("tree/sub/item")) == "original item");
            TEST_CHECK(
                read(f.destination("tree/keep-original")) == "outside edit"
                && read(f.destination("tree/user-added")) == "user addition"
            );
            TEST_CHECK(fs::read_symlink(f.destination("tree/original-link")) == "original-missing");
            TEST_CHECK(!fs::exists(f.destination("tree/sub/keep")) && !fs::exists(f.destination("tree/sub/fresh")));
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(
                service.copyReceipt()
                && luciole::sameIdentity(after, luciole::transfer::info(AT_FDCWD, f.destination("tree").native()))
            );
          }
          if (finishUndone) {
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(service.copyReceipt());
          }
          dropTransferHistory(pump, service);
          TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
          TEST_CHECK(read(f.source("one/tree/sub/item")) == "first" && read(f.source("two/tree/sub/item")) == "second");
          for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
            TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
          }
        }
      }
    }
  }
  void testNestedCopyAncestor(Pump& pump) {
    for (const bool newOuter : {false, true}) {
      Fixture f;
      luciole::TransferService service;
      fs::create_directories(f.source("one/outer/tree/sub"));
      fs::create_directories(f.source("two/outer"));
      fs::create_directories(f.source("three/outer"));
      write(f.source("one/outer/tree/sub/item"), "first copy");
      write(f.source("two/outer/tree"), "replacement file");
      write(f.source("three/outer/final"), "final copy");
      if (!newOuter) {
        fs::create_directories(f.destination("outer/tree/sub"));
        write(f.destination("outer/tree/sub/item"), "original");
        write(f.destination("outer/keep"), "kept");
      }
      const auto first = location(f.source("one/outer"));
      const auto last = location(f.source("three/outer"));
      pump.run(
          service, {first, location(f.source("two/outer")), last}, f.destination(""), TransferAction::Copy,
          [&](const auto& c) {
            return c.source == last || !c.canMerge ? TransferConflictChoice::Replace : TransferConflictChoice::Merge;
          }
      );
      if (!service.copyReceipt()) {
        std::println(stderr, "{}", service.report());
      }
      TEST_CHECK(service.copyReceipt() && read(f.destination("outer/final")) == "final copy");
      for (int n = 0; n < 3; ++n) {
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(service.copyReceipt());
        if (newOuter) {
          TEST_CHECK(!fs::exists(f.destination("outer")));
        } else {
          TEST_CHECK(
              read(f.destination("outer/tree/sub/item")) == "original" && read(f.destination("outer/keep")) == "kept"
          );
        }
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(service.copyReceipt() && read(f.destination("outer/final")) == "final copy");
      }
      dropTransferHistory(pump, service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
      TEST_CHECK(
          read(f.source("one/outer/tree/sub/item")) == "first copy"
          && read(f.source("two/outer/tree")) == "replacement file"
      );
    }
  }
  void testCopyAncestorGuards(Pump& pump) {
    for (int change = 0; change < 4; ++change) {
      Fixture f;
      {
        luciole::TransferService service;
        fs::create_directories(f.destination("tree/sub"));
        fs::create_directories(f.source("one/tree/sub"));
        fs::create_directories(f.source("two/tree"));
        write(f.destination("tree/sub/item"), "original");
        write(f.source("one/tree/sub/item"), "first copy");
        write(f.source("two/tree/final"), "final copy");
        const auto last = location(f.source("two/tree"));
        pump.run(
            service, {location(f.source("one/tree")), last}, f.destination(""), TransferAction::Copy,
            [&](const auto& c) {
              return c.source == last || !c.canMerge ? TransferConflictChoice::Replace : TransferConflictChoice::Merge;
            }
        );
        TEST_CHECK(service.copyReceipt());
        if (change == 0) {
          write(f.destination("tree/user-added"), "user addition");
        } else if (change == 1) {
          write(f.destination("tree/final"), "edited");
        } else if (change == 2) {
          const auto previous = service.copyReceipt();
          pump.replayCopy(service, previous);
          TEST_CHECK(service.copyReceipt() && read(f.destination("tree/sub/item")) == "original");
          write(f.destination("tree/sub/item"), "edited original");
        } else {
          pump.replayCopy(service, service.copyReceipt());
          TEST_CHECK(service.copyReceipt());
          write(f.destination("tree/later"), "later original child");
        }
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(!service.copyReceipt() && service.historyRetired());
        TEST_CHECK(read(f.source("one/tree/sub/item")) == "first copy");
        if (change == 0) {
          TEST_CHECK(read(f.destination("tree/user-added")) == "user addition");
        }
        if (change == 2) {
          TEST_CHECK(read(f.destination("tree/sub/item")) == "edited original");
        }
        if (change == 3) {
          TEST_CHECK(read(f.destination("tree/later")) == "later original child");
        }
      }
      drainHistoryCleanup();
      (void)luciole::CopyReceipt::takeCleanupErrors();
    }
  }
  void testPrivateParentReconstructionCancellation() {
    Fixture f;
    fs::create_directories(f.source("one/tree"));
    fs::create_directories(f.source("two/tree"));
    fs::create_directories(f.destination("tree"));
    for (int n = 0; n < 128; ++n) {
      write(f.source("one/tree/" + std::to_string(n)), "copy" + std::to_string(n));
      write(f.destination("tree/" + std::to_string(n)), "old" + std::to_string(n));
    }
    write(f.source("two/tree/final"), "final result");
    const auto old = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
    auto destination = luciole::checkedFd(::open(f.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto binding = std::make_shared<const luciole::transfer::Destination>(
        luciole::transfer::Destination{location(f.destination("")), luciole::statFd(destination.get()), {}}
    );
    std::atomic<std::uint64_t> bytes{0};
    const auto first = location(f.source("one/tree"));
    luciole::transfer::Work work({}, bytes, [&](const auto& source, const auto&, const auto&, const auto&, bool) {
      return source.location == first ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
    });
    work.history = std::make_shared<luciole::HistoryRevisions>();
    std::vector<std::shared_ptr<const luciole::CopyEffect>> effects;
    std::size_t remaining = 16384;
    work.prepareCopy = [&](const auto&, const auto& target, int parent, int stage, bool replacing) {
      return luciole::CopyEffect::prepare(target, parent, stage, replacing, remaining, {}, work.history);
    };
    work.recordCopy = [&](const auto& proof, int stage) {
      effects.push_back(proof->published(stage, destination.get()));
    };
    for (const auto& source : {first, location(f.source("two/tree"))}) {
      const auto parent = *source.parent()->nativePath();
      auto fd = luciole::checkedFd(::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      luciole::transfer::Source input{
          0,
          source,
          {},
          *source.basename(),
          luciole::transfer::info(fd.get(), *source.basename()),
          parent,
          luciole::statFd(fd.get())
      };
      luciole::transfer::Node node(std::move(input), binding, luciole::TransferResult(source));
      luciole::transfer::execute(node, TransferAction::Copy, work, false);
      TEST_CHECK(node.result.outcome == TransferOutcome::Copied && !node.result.error);
    }
    const auto retained = retainedItem(f, old);
    luciole::CancelToken cancelled;
    cancelled.cancel();
    bool preflightRefused = false;
    try {
      (void)luciole::CopyReceipt::capture(effects, TransferAction::Copy, cancelled);
    } catch (const luciole::FileErrorException& error) {
      TEST_CHECK(error.error().kind == luciole::FileErrorKind::Cancelled);
      preflightRefused = true;
    }
    TEST_CHECK(preflightRefused && read(retained / "0") == "copy0");
    luciole::CancelToken token;
    std::atomic<bool> interrupted{false};
    std::jthread cancel([&](const std::stop_token& stop) {
      while (!stop.stop_requested()) {
        if (read(retained / "0") == "old0") {
          interrupted.store(true);
          token.cancel();
          return;
        }
        std::this_thread::yield();
      }
    });
    bool refused = false;
    std::shared_ptr<const luciole::CopyReceipt> receipt;
    try {
      receipt = luciole::CopyReceipt::capture(effects, TransferAction::Copy, token);
    } catch (const luciole::FileErrorException&) {
      refused = true;
    }
    cancel.request_stop();
    cancel.join();
    // Cancellation can arrive after capture completes. Neither scheduling order may lose data.
    TEST_CHECK(refused ? interrupted.load() && token.cancelled() : receipt && receipt->size() == 1);
    TEST_CHECK(read(f.destination("tree/final")) == "final result");
    for (int n = 0; n < 128; ++n) {
      unsigned count = 0;
      const auto value = "old" + std::to_string(n);
      for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
        if (entry.is_regular_file() && read(entry.path()) == value) {
          ++count;
        }
      }
      TEST_CHECK(count == 1 && read(f.source("one/tree/" + std::to_string(n))) == "copy" + std::to_string(n));
    }
    receipt.reset();
    effects.clear();
    drainHistoryCleanup();
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty() == !refused);
  }
} // namespace

int main() {
  return runTransferChecks("Transfer overlapping copy", [](Pump& pump) {
    testOverlappingCopies(pump);
    testOverlappingCopyGuards(pump);
    testChangedOverlapDuringTransfer(pump);
    testCopyReplacedAncestor(pump);
    testCopyIntoExistingAncestor(pump);
    testNestedCopyAncestor(pump);
    testCopyAncestorGuards(pump);
    testPrivateParentReconstructionCancellation();
  });
}
