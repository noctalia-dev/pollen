#include "fs/cancel_token.h"
#include "fs/posix_fd.h"
#include "operations/history/copy_receipt.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <memory>
#include <print>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
  using namespace test;

  void testCopiedMoveHistory(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      std::println("Copied Move history skipped: /dev/shm unavailable");
      return;
    }
    Fixture source;
    Fixture target("/dev/shm");
    if (!differentDevices(source, target)) {
      std::println("Copied Move history skipped: fixtures share a device");
      return;
    }
    const auto raw = std::string("raw-") + static_cast<char>(0xff);
    fs::create_directories(source.source("tree/nested/empty"));
    write(source.source("tree/nested/文.txt"), "nested data");
    fs::create_hard_link(source.source("tree/nested/文.txt"), source.source("tree/nested/alias"));
    fs::create_symlink("missing", source.source("tree/dangling"));
    write(source.source(raw), "raw data");
    write(source.source("plain"), "aliased source");
    fs::create_hard_link(source.source("plain"), source.source("linked"));
    struct stat original{}, originalFile{}, plain{};
    TEST_CHECK(::stat(source.source("tree").c_str(), &original) == 0);
    TEST_CHECK(::stat(source.source("tree/nested/文.txt").c_str(), &originalFile) == 0);
    TEST_CHECK(::stat(source.source("plain").c_str(), &plain) == 0);
    luciole::TransferService service;
    pump.run(
        service,
        {location(source.source("tree")), location(source.source(raw)), location(source.source("plain")),
         location(source.source("linked"))},
        target.destination(""), TransferAction::Move
    );
    auto receipt = service.takeReceipt();
    for (const auto& outcome : service.results()) {
      if (outcome.error) {
        std::println(stderr, "Cross-filesystem Move: {}", outcome.error->message);
      }
    }
    TEST_CHECK(receipt && receipt->size() == 4 && !fs::exists(source.source("tree")));
    noPrivateMoves(source);
    // Open payload descriptors would keep deleted source data allocated after a Move.
    for (const auto& entry : fs::directory_iterator("/proc/self/fd")) {
      struct stat held{};
      if (::stat(entry.path().c_str(), &held) == 0) {
        TEST_CHECK(!luciole::sameIdentity(plain, held));
      }
    }
    struct stat copied{};
    TEST_CHECK(::stat(target.destination("tree").c_str(), &copied) == 0);
    write(target.destination("later"), "keep destination sibling");
    write(source.source("later"), "keep source sibling");
    for (int repeat = 0; repeat < 3; ++repeat) {
      pump.replay(service, receipt);
      auto redo = service.takeReceipt();
      TEST_CHECK(redo && !service.historyRetired());
      TEST_CHECK(read(source.source("tree/nested/文.txt")) == "nested data" && !fs::exists(target.destination("tree")));
      struct stat actual{}, alias{};
      TEST_CHECK(::stat(source.source("tree").c_str(), &actual) == 0 && S_ISDIR(actual.st_mode));
      TEST_CHECK(
          ::stat(source.source("tree/nested/alias").c_str(), &alias) == 0 && alias.st_size == originalFile.st_size
      );
      TEST_CHECK(fs::read_symlink(source.source("tree/dangling")) == "missing");
      TEST_CHECK(read(source.source(raw)) == "raw data");
      pump.replay(service, receipt);
      TEST_CHECK(!service.receipt() && service.historyRetired());
      pump.replay(service, redo);
      receipt = service.takeReceipt();
      TEST_CHECK(receipt && !fs::exists(source.source("tree")));
      TEST_CHECK(::stat(target.destination("tree").c_str(), &actual) == 0 && luciole::sameIdentity(copied, actual));
      TEST_CHECK(read(target.destination("linked")) == "aliased source");
    }
    TEST_CHECK(
        read(target.destination("later")) == "keep destination sibling"
        && read(source.source("later")) == "keep source sibling"
    );
    receipt.reset();
    noPrivateMoves(source);
    noPrivateMoves(target);
  }
  void testCopiedMoveReplacements(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    for (unsigned shape = 0; shape < 4; ++shape) {
      Fixture source;
      Fixture target("/dev/shm");
      if (!differentDevices(source, target)) {
        return;
      }
      if (shape & 1U) {
        fs::create_directory(source.source("item"));
        write(source.source("item/new"), "incoming");
      } else {
        write(source.source("item"), "incoming");
      }
      if (shape & 2U) {
        fs::create_directory(target.destination("item"));
        write(target.destination("item/old"), "previous");
      } else {
        write(target.destination("item"), "previous");
      }
      struct stat original{}, previous{};
      TEST_CHECK(
          ::stat(source.source("item").c_str(), &original) == 0
          && ::stat(target.destination("item").c_str(), &previous) == 0
      );
      luciole::TransferService service;
      pump.run(
          service, {location(source.source("item"))}, target.destination(""), TransferAction::Move,
          [](const auto&) { return TransferConflictChoice::Replace; }
      );
      auto receipt = service.takeReceipt();
      TEST_CHECK(receipt);
      pump.replay(service, receipt);
      receipt = service.takeReceipt();
      TEST_CHECK(receipt && read((shape & 1U) ? source.source("item/new") : source.source("item")) == "incoming");
      TEST_CHECK(read((shape & 2U) ? target.destination("item/old") : target.destination("item")) == "previous");
      struct stat actual{};
      TEST_CHECK(
          ::stat(source.source("item").c_str(), &actual) == 0
          && (actual.st_mode & S_IFMT) == (original.st_mode & S_IFMT)
      );
      TEST_CHECK(::stat(target.destination("item").c_str(), &actual) == 0 && luciole::sameIdentity(previous, actual));
      if (shape & 1U) {
        pump.replay(service, receipt);
        receipt = service.takeReceipt();
        TEST_CHECK(receipt && !fs::exists(source.source("item")));
        TEST_CHECK(read(target.destination("item/new")) == "incoming");
      }
      receipt.reset();
      noPrivateMoves(source);
      noPrivateMoves(target);
    }
  }
  void testCopiedMoveGuards(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    for (unsigned changed = 0; changed < 4; ++changed) {
      Fixture source;
      Fixture target("/dev/shm");
      if (!differentDevices(source, target)) {
        return;
      }
      write(source.source("a"), "source a");
      write(source.source("b"), "source b");
      write(target.destination("a"), "previous");
      {
        luciole::TransferService service;
        pump.run(
            service, {location(source.source("a")), location(source.source("b"))}, target.destination(""),
            TransferAction::Move, [](const auto&) { return TransferConflictChoice::Replace; }
        );
        auto receipt = service.takeReceipt();
        TEST_CHECK(receipt);
        if (changed == 0) {
          write(source.source("b"), "occupied");
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && !service.historyRetired());
          TEST_CHECK(
              !fs::exists(source.source("a"))
              && read(source.source("b")) == "occupied"
              && read(target.destination("a")) == "source a"
          );
          fs::remove(source.source("b"));
          pump.replay(service, receipt);
          auto redo = service.takeReceipt();
          TEST_CHECK(redo && read(source.source("a")) == "source a");
          luciole::CancelToken token;
          token.cancel();
          std::atomic<std::size_t> completed{0};
          const auto cancelled = redo->reverse(token, completed);
          TEST_CHECK(!cancelled.receipt && !cancelled.retireHistory && completed.load() == 2);
          TEST_CHECK(read(source.source("b")) == "source b");
        } else if (changed == 1) {
          write(target.destination("b"), "user changed target");
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && service.historyRetired());
          TEST_CHECK(!fs::exists(source.source("a")) && read(target.destination("b")) == "user changed target");
        } else if (changed == 2) {
          fs::rename(source.source(""), source.root / "held-source");
          fs::create_directory(source.source(""));
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && service.historyRetired());
          TEST_CHECK(fs::is_empty(source.source("")) && read(target.destination("a")) == "source a");
        } else {
          pump.replay(service, receipt);
          receipt = service.takeReceipt();
          TEST_CHECK(receipt);
          write(source.source("b"), "edited after undo");
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && service.historyRetired());
          TEST_CHECK(
              read(source.source("a")) == "source a"
              && read(source.source("b")) == "edited after undo"
              && read(target.destination("a")) == "previous"
          );
        }
      }
      drainHistoryCleanup();
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      TEST_CHECK(errors.empty() == (changed == 0));
    }
  }
  void testCopiedMovePartialAndNames(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    Fixture source;
    Fixture target("/dev/shm");
    if (!differentDevices(source, target)) {
      return;
    }
    write(source.source("a"), "first data");
    write(source.source("b"), "second data");
    write(target.destination("b"), "previous");
    {
      luciole::TransferService service;
      pump.run(
          service, {location(source.source("a")), location(source.source("b"))}, target.destination(""),
          TransferAction::Move, [&](const auto&) {
            write(source.source("a"), "edited before retirement");
            return TransferConflictChoice::Replace;
          }
      );
      TEST_CHECK(
          !service.receipt()
          && service.results()[0].outcome == TransferOutcome::Partial
          && service.results()[1].outcome == TransferOutcome::Moved
      );
      TEST_CHECK(
          read(source.source("a")) == "edited before retirement" && read(target.destination("a")) == "first data"
      );
      TEST_CHECK(!fs::exists(source.source("b")) && read(target.destination("b")) == "second data");
      TEST_CHECK(service.results()[1].error && service.results()[1].error->message.contains("Inspect"));
    }
    drainHistoryCleanup();
    TEST_CHECK(!luciole::CopyReceipt::takeCleanupErrors().empty());
    write(source.source("named.txt"), "numbered");
    write(source.source("skip"), "source skip");
    write(target.destination("named.txt"), "leave original");
    write(target.destination("skip"), "target skip");
    {
      luciole::TransferService service;
      pump.run(
          service, {location(source.source("named.txt")), location(source.source("skip"))}, target.destination(""),
          TransferAction::Move, [](const auto& conflict) {
            return conflict.name == "skip" ? TransferConflictChoice::Skip : TransferConflictChoice::KeepBoth;
          }
      );
      auto receipt = service.takeReceipt();
      TEST_CHECK(receipt && receipt->size() == 1 && read(target.destination("named (1).txt")) == "numbered");
      pump.replay(service, receipt);
      TEST_CHECK(
          service.receipt()
          && read(source.source("named.txt")) == "numbered"
          && !fs::exists(target.destination("named (1).txt"))
      );
      TEST_CHECK(
          read(target.destination("named.txt")) == "leave original"
          && read(source.source("skip")) == "source skip"
          && read(target.destination("skip")) == "target skip"
      );
    }
    drainHistoryCleanup();
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
  }
  void testMixedMoveMerges(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    for (bool mixed : {false, true}) {
      for (bool discardUndone : {false, true}) {
        Fixture source;
        Fixture target("/dev/shm");
        if (!differentDevices(source, target)) {
          return;
        }
        fs::create_directories(source.source("tree/sub/empty"));
        fs::create_directories(target.destination("tree/sub/empty"));
        const auto raw = std::string("raw-") + static_cast<char>(0xff);
        write(source.source("tree/sub/value"), "incoming");
        write(source.source("tree/sub/文.txt"), "Unicode");
        write(source.source("tree/sub/" + raw), "raw");
        fs::create_symlink("missing", source.source("tree/sub/broken"));
        write(target.destination("tree/sub/value"), "previous");
        write(target.destination("tree/sub/keep"), "unrelated");
        std::vector<luciole::Location> selected{location(source.source("tree"))};
        struct stat original{}, sub{}, destination{}, previous{}, native{};
        TEST_CHECK(::stat(source.source("tree").c_str(), &original) == 0);
        TEST_CHECK(::stat(source.source("tree/sub").c_str(), &sub) == 0);
        TEST_CHECK(::stat(target.destination("tree/sub").c_str(), &destination) == 0);
        TEST_CHECK(::stat(target.destination("tree/sub/value").c_str(), &previous) == 0);
        if (mixed) {
          write(target.source("native"), "renamed");
          write(target.destination("native"), "native predecessor");
          fs::create_directories(target.source("merged/empty"));
          fs::create_directories(target.destination("merged/empty"));
          write(target.source("merged/file"), "native merge");
          TEST_CHECK(::stat(target.source("native").c_str(), &native) == 0);
          selected.push_back(location(target.source("native")));
          selected.push_back(location(target.source("merged")));
        }
        luciole::TransferService service;
        pump.run(service, selected, target.destination(""), TransferAction::Move, [](const auto& conflict) {
          return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        });
        auto receipt = service.takeReceipt();
        TEST_CHECK(receipt && !fs::exists(source.source("tree")));
        write(target.destination("tree/sub/later"), "later sibling");
        for (int cycle = 0; cycle < 2; ++cycle) {
          const auto old = receipt;
          pump.replay(service, receipt);
          receipt = service.takeReceipt();
          if (!receipt) {
            for (const auto& result : service.results()) {
              if (result.error) {
                std::println("Merge Undo: {}", result.error->message);
              }
            }
          }
          TEST_CHECK(receipt);
          TEST_CHECK(read(source.source("tree/sub/value")) == "incoming");
          TEST_CHECK(read(source.source("tree/sub/文.txt")) == "Unicode");
          TEST_CHECK(read(source.source("tree/sub/" + raw)) == "raw");
          TEST_CHECK(fs::read_symlink(source.source("tree/sub/broken")) == "missing");
          struct stat actual{};
          TEST_CHECK(::stat(source.source("tree").c_str(), &actual) == 0 && luciole::sameIdentity(original, actual));
          TEST_CHECK(::stat(source.source("tree/sub").c_str(), &actual) == 0 && luciole::sameIdentity(sub, actual));
          TEST_CHECK(
              ::stat(target.destination("tree/sub/value").c_str(), &actual) == 0
              && luciole::sameIdentity(previous, actual)
          );
          if (mixed) {
            TEST_CHECK(::stat(target.source("native").c_str(), &actual) == 0 && luciole::sameIdentity(native, actual));
            TEST_CHECK(read(target.source("merged/file")) == "native merge");
            TEST_CHECK(read(target.destination("native")) == "native predecessor");
          }
          if (discardUndone && cycle == 1) {
            break;
          }
          pump.replay(service, receipt);
          receipt = service.takeReceipt();
          if (!receipt) {
            for (const auto& result : service.results()) {
              if (result.error) {
                std::println("Merge Redo: {}", result.error->message);
              }
            }
          }
          TEST_CHECK(receipt && !fs::exists(source.source("tree")));
          TEST_CHECK(read(target.destination("tree/sub/value")) == "incoming");
          if (mixed) {
            TEST_CHECK(!fs::exists(target.source("native")) && !fs::exists(target.source("merged")));
            TEST_CHECK(
                ::stat(target.destination("native").c_str(), &actual) == 0 && luciole::sameIdentity(native, actual)
            );
          }
        }
        TEST_CHECK(read(target.destination("tree/sub/keep")) == "unrelated");
        TEST_CHECK(read(target.destination("tree/sub/later")) == "later sibling");
        struct stat actual{};
        TEST_CHECK(
            ::stat(target.destination("tree/sub").c_str(), &actual) == 0 && luciole::sameIdentity(destination, actual)
        );
        receipt.reset();
        noPrivateMoves(source);
        noPrivateMoves(target);
      }
    }
  }
  void testMixedMoveGuards(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
      [&] {
        Fixture source;
        Fixture target("/dev/shm");
        if (!differentDevices(source, target)) {
          return;
        }
        fs::create_directories(source.source("tree/sub"));
        fs::create_directories(target.destination("tree/sub"));
        write(source.source("tree/sub/file"), "copied");
        write(target.source("native"), "renamed");
        luciole::TransferService service;
        pump.run(
            service, {location(source.source("tree")), location(target.source("native"))}, target.destination(""),
            TransferAction::Move, [](const auto&) { return TransferConflictChoice::Merge; }
        );
        auto receipt = service.takeReceipt();
        TEST_CHECK(receipt);
        if (scenario == 0) {
          fs::create_directory(source.source("tree"));
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && !service.historyRetired());
          TEST_CHECK(!fs::exists(target.source("native")) && read(target.destination("native")) == "renamed");
          fs::remove(source.source("tree"));
        } else if (scenario == 1) {
          luciole::CancelToken cancelled;
          cancelled.cancel();
          std::atomic<std::size_t> completed{0};
          const auto reply = receipt->reverse(cancelled, completed);
          TEST_CHECK(!reply.receipt && !reply.retireHistory && completed.load() == receipt->size());
          TEST_CHECK(!fs::exists(source.source("tree")) && !fs::exists(target.source("native")));
        } else if (scenario == 2) {
          write(target.destination("tree/sub/file"), "modified copied item");
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && service.historyRetired());
          TEST_CHECK(!fs::exists(source.source("tree")) && !fs::exists(target.source("native")));
          return;
        }
        pump.replay(service, receipt);
        auto redo = service.takeReceipt();
        TEST_CHECK(
            redo && read(source.source("tree/sub/file")) == "copied" && read(target.source("native")) == "renamed"
        );
        if (scenario == 3 || scenario == 4) {
          if (scenario == 3) {
            write(source.source("tree/sub/later"), "do not move");
          } else {
            fs::rename(source.source("tree"), source.source("held"));
            fs::create_directories(source.source("tree/sub"));
          }
          pump.replay(service, redo);
          TEST_CHECK(!service.receipt() && service.historyRetired());
          TEST_CHECK(read(target.source("native")) == "renamed" && !fs::exists(target.destination("native")));
          TEST_CHECK(!fs::exists(target.destination("tree/sub/file")));
          return;
        }
        pump.replay(service, receipt); // Old owner cannot replay a later generation.
        TEST_CHECK(!service.receipt() && service.historyRetired());
        pump.replay(service, redo);
        TEST_CHECK(service.receipt() && !fs::exists(source.source("tree")));
      }();
      drainHistoryCleanup();
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      TEST_CHECK(errors.empty() == (scenario < 2));
    }
  }
  void testCopiedMergeEmptyAndPartial(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      return;
    }
    for (bool partial : {false, true}) {
      [&] {
        Fixture source;
        Fixture target("/dev/shm");
        if (!differentDevices(source, target)) {
          return;
        }
        fs::create_directories(source.source("tree/a"));
        fs::create_directories(target.destination("tree/a"));
        if (partial) {
          write(source.source("tree/b"), "incoming");
          write(target.destination("tree/b"), "existing");
        }
        luciole::TransferService service;
        pump.run(
            service, {location(source.source("tree"))}, target.destination(""), TransferAction::Move,
            [](const auto& conflict) {
              return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Skip;
            }
        );
        auto receipt = service.takeReceipt();
        TEST_CHECK(static_cast<bool>(receipt) == !partial);
        if (partial) {
          TEST_CHECK(service.results().front().outcome == TransferOutcome::Partial);
          TEST_CHECK(read(source.source("tree/b")) == "incoming" && read(target.destination("tree/b")) == "existing");
          TEST_CHECK(!fs::exists(source.source("tree/a")) && service.report().contains("Retained item for inspection"));
        } else {
          TEST_CHECK(!fs::exists(source.source("tree")));
          pump.replay(service, receipt);
          receipt = service.takeReceipt();
          TEST_CHECK(receipt && fs::is_directory(source.source("tree/a")));
          pump.replay(service, receipt);
          TEST_CHECK(service.receipt() && !fs::exists(source.source("tree")));
        }
      }();
      drainHistoryCleanup();
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      TEST_CHECK(errors.empty() == !partial);
    }
  }
  void testCrossFilesystem(Pump& pump) {
    if (::access("/dev/shm", W_OK) != 0) {
      std::println("Cross-filesystem check skipped: /dev/shm unavailable");
      return;
    }
    Fixture source;
    Fixture target("/dev/shm");
    struct stat a{}, b{};
    TEST_CHECK(::stat(source.root.c_str(), &a) == 0 && ::stat(target.root.c_str(), &b) == 0);
    if (a.st_dev == b.st_dev) {
      std::println("Cross-filesystem check skipped: fixtures share a filesystem");
      return;
    }
    // No history callbacks: a publication replaced during the durability flush still protects the original.
    {
      const auto original = location(source.source("item"));
      write(source.source("item"), "incoming");
      write(target.destination("replacement"), "external");
      const auto from = luciole::transfer::directory(AT_FDCWD, source.source("").native());
      const auto to = luciole::transfer::directory(AT_FDCWD, target.destination("").native());
      auto destination = std::make_shared<const luciole::transfer::Destination>(
          luciole::transfer::Destination{location(target.destination("")), luciole::statFd(to.get()), {}}
      );
      luciole::transfer::Node node(
          {0,
           original,
           {},
           "item",
           luciole::transfer::info(from.get(), "item"),
           source.source("").native(),
           luciole::statFd(from.get())},
          destination, luciole::TransferResult(original)
      );
      std::atomic<std::uint64_t> bytes{0};
      luciole::transfer::Work work({}, bytes, {});
      work.writeback.ops.sync = [&](int) {
        if (fs::exists(target.destination("item"))) {
          TEST_CHECK(read(target.destination("item")) == "incoming");
          fs::rename(target.destination("replacement"), target.destination("item"));
        }
      };
      luciole::transfer::execute(node, TransferAction::Move, work, false);
      luciole::transfer::flushMoves(work);
      TEST_CHECK(node.result.outcome == TransferOutcome::Partial && node.result.error);
      TEST_CHECK(read(source.source("item")) == "incoming" && read(target.destination("item")) == "external");
    }
    fs::create_directories(source.source("tree/sub"));
    write(source.source("tree/sub/data"), "cross filesystem");
    fs::create_hard_link(source.source("tree/sub/data"), source.source("tree/sub/linked"));
    fs::create_symlink("missing", source.source("tree/broken"));
    luciole::TransferService service;
    pump.run(service, {location(source.source("tree"))}, target.destination(""), TransferAction::Move);
    TEST_CHECK(service.receipt());
    TEST_CHECK(
        service.results()[0].outcome == TransferOutcome::Moved
        && !fs::exists(source.source("tree"))
        && read(target.destination("tree/sub/linked")) == "cross filesystem"
        && fs::is_symlink(target.destination("tree/broken"))
    );
    fs::create_directories(source.source("merge/sub"));
    fs::create_directories(target.destination("merge/sub"));
    write(source.source("merge/sub/value"), "cross-filesystem merge");
    write(target.destination("merge/sub/keep"), "existing");
    pump.run(
        service, {location(source.source("merge"))}, target.destination(""), TransferAction::Move,
        [](const auto&) { return TransferConflictChoice::Merge; }
    );
    TEST_CHECK(service.results().front().outcome == TransferOutcome::Moved && !fs::exists(source.source("merge")));
    TEST_CHECK(
        read(target.destination("merge/sub/value")) == "cross-filesystem merge"
        && read(target.destination("merge/sub/keep")) == "existing"
    );
    // Sources are removed in durability batches; every item, including a final partial batch, still completes.
    std::vector<luciole::Location> many;
    for (int index = 0; index < 150; ++index) {
      const auto name = std::format("batch-{:03d}", index);
      write(source.source(name), name);
      many.push_back(location(source.source(name)));
    }
    fs::create_directories(source.source("wide"));
    fs::create_directories(target.destination("wide"));
    for (int index = 0; index < 70; ++index) {
      write(source.source(std::format("wide/child-{:02d}", index)), "child");
    }
    many.push_back(location(source.source("wide")));
    pump.run(service, many, target.destination(""), TransferAction::Move, [](const auto&) {
      return TransferConflictChoice::Merge;
    });
    TEST_CHECK(service.results().size() == 151);
    TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
      return result.outcome == TransferOutcome::Moved;
    }));
    TEST_CHECK(!fs::exists(source.source("batch-000")) && !fs::exists(source.source("batch-149")));
    TEST_CHECK(read(target.destination("batch-149")) == "batch-149" && !fs::exists(source.source("wide")));
    TEST_CHECK(read(target.destination("wide/child-69")) == "child");
    source.clean();
    target.clean();
  }
  void testSourceFilesystemCleanup(Pump& pump, const std::string& parent) {
    Fixture source(parent);
    Fixture target;
    const auto sourceFd = luciole::checkedFd(::open(source.root.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    const auto targetFd = luciole::checkedFd(::open(target.root.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    TEST_CHECK(luciole::statFd(sourceFd.get()).st_dev != luciole::statFd(targetFd.get()).st_dev);
    for (const bool applicationHistory : {false, true}) {
      luciole::TransferService service;
      if (applicationHistory) {
        service.useOperationHistory();
      }
      const auto* name = applicationHistory ? "application" : "worker";
      write(source.source(name), "single file");
      pump.run(service, {location(source.source(name))}, target.destination(""), TransferAction::Move);
      TEST_CHECK(service.results().size() == 1);
      TEST_CHECK(service.results().front().outcome == TransferOutcome::Moved);
      TEST_CHECK(!service.results().front().error && !fs::exists(source.source(name)));
      TEST_CHECK(read(target.destination(name)) == "single file");
      fs::remove(target.destination(name));

      fs::create_directories(source.source(std::string(name) + "/nested/empty"));
      write(source.source(std::string(name) + "/first"), "first payload");
      write(source.source(std::string(name) + "/nested/second"), "second payload");
      write(source.source("canary"), "unrelated source");
      pump.run(service, {location(source.source(name))}, target.destination(""), TransferAction::Move);
      TEST_CHECK(service.results().front().outcome == TransferOutcome::Moved);
      TEST_CHECK(!service.results().front().error && !fs::exists(source.source(name)));
      TEST_CHECK(read(target.destination(std::string(name) + "/first")) == "first payload");
      TEST_CHECK(read(target.destination(std::string(name) + "/nested/second")) == "second payload");
      TEST_CHECK(fs::is_empty(target.destination(std::string(name) + "/nested/empty")));
      TEST_CHECK(read(source.source("canary")) == "unrelated source");
    }
    source.clean();
    target.clean();
  }
  void testDestinationFilesystem(Pump& pump, const std::string& parent) {
    Fixture source;
    Fixture target(parent);
    TEST_CHECK(differentDevices(source, target));
    write(source.source("canary"), "unrelated source");
    write(target.destination("canary"), "unrelated destination");
    for (const auto action : {TransferAction::Copy, TransferAction::Move}) {
      for (const bool replacing : {false, true}) {
        luciole::TransferService service({.sync = [](int fd) {
          TEST_CHECK(::syncfs(fd) == 0);
          // Expire the kernel's usual FUSE attribute cache around publication and source cleanup.
          std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        }});
        service.useOperationHistory();
        const auto name = std::format("{}-{}", action == TransferAction::Copy ? "copy" : "move", replacing);
        const auto input = source.source(name);
        const auto output = target.destination(name);
        fs::create_directories(input / "nested/empty");
        for (int i = 0; i < 164; ++i) {
          write(input / std::format("file-{:03d}", i), std::format("payload-{}", i));
        }
        write(input / "nested/data", "nested payload");
        if (replacing) {
          fs::create_directories(output / "previous");
          write(output / "previous/data", "previous payload");
        }
        const auto verify = [&](const fs::path& folder) {
          TEST_CHECK(std::distance(fs::directory_iterator(folder), fs::directory_iterator{}) == 165);
          for (int i = 0; i < 164; ++i) {
            TEST_CHECK(read(folder / std::format("file-{:03d}", i)) == std::format("payload-{}", i));
          }
          TEST_CHECK(read(folder / "nested/data") == "nested payload" && fs::is_empty(folder / "nested/empty"));
        };
        pump.run(service, {location(input)}, target.destination(""), action, [](const auto&) {
          return TransferConflictChoice::Replace;
        });
        if (service.results().front().error) {
          std::println(stderr, "{}", service.report());
        }
        TEST_CHECK(!service.results().front().error);
        TEST_CHECK(
            service.results().front().outcome
            == (action == TransferAction::Copy ? TransferOutcome::Copied : TransferOutcome::Moved)
        );
        TEST_CHECK(fs::exists(input) == (action == TransferAction::Copy));
        verify(output);
        for (int replay = 0; replay < 2; ++replay) {
          if (action == TransferAction::Copy) {
            pump.replayCopy(service, service.copyReceipt());
          } else {
            pump.replay(service, service.receipt());
          }
          TEST_CHECK(!service.results().front().error);
          if (replay == 0) {
            TEST_CHECK(!fs::exists(output));
            verify(input);
          } else {
            verify(output);
          }
        }
        // A child edit keeps its containing directory's namespace unchanged; Undo must still refuse it.
        write(output / "file-000", "external edit");
        if (action == TransferAction::Copy) {
          pump.replayCopy(service, service.copyReceipt());
        } else {
          pump.replay(service, service.receipt());
        }
        TEST_CHECK(service.results().front().error && service.historyRetired());
        TEST_CHECK(read(output / "file-000") == "external edit");
        TEST_CHECK(read(source.source("canary")) == "unrelated source");
        TEST_CHECK(read(target.destination("canary")) == "unrelated destination");
      }
    }
    source.clean();
    target.clean();
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    TEST_CHECK(luciole::transfer::takeCleanupErrors().empty());
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string_view(argv[1]) == "--source-filesystem") {
    TEST_CHECK(fs::is_directory(argv[2]) && fs::is_empty(argv[2]));
    return runTransferChecks("Source filesystem cleanup", [&](Pump& pump) {
      testSourceFilesystemCleanup(pump, argv[2]);
    });
  }
  if (argc == 3 && std::string_view(argv[1]) == "--destination-filesystem") {
    TEST_CHECK(fs::is_directory(argv[2]) && fs::is_empty(argv[2]));
    return runTransferChecks("Destination filesystem history", [&](Pump& pump) {
      testDestinationFilesystem(pump, argv[2]);
    });
  }
  TEST_CHECK(argc == 1);
  return runTransferChecks("Transfer copied move", [](Pump& pump) {
    testCopiedMoveHistory(pump);
    testCopiedMoveReplacements(pump);
    testCopiedMoveGuards(pump);
    testCopiedMovePartialAndNames(pump);
    testMixedMoveMerges(pump);
    testMixedMoveGuards(pump);
    testCopiedMergeEmptyAndPartial(pump);
    testCrossFilesystem(pump);
  });
}
