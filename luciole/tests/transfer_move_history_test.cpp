#include "fs/cancel_token.h"
#include "fs/posix_fd.h"
#include "fs/removable_block_device.h"
#include "operations/creation_stage.h"
#include "operations/history/copy_receipt.h"
#include "operations/transfer/provider_transfer.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "timestamp_fixture.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <linux/fs.h>
#include <memory>
#include <print>
#include <semaphore>
#include <string>
#include <string_view>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace test;

  void testMoveReplacementRecovery(Pump& pump) {
    for (const bool finishUndone : {false, true}) {
      for (int kind = 0; kind < 4; ++kind) {
        Fixture f;
        luciole::TransferService service;
        const std::string name = "item 文";
        if (kind == 1 || kind == 2) {
          fs::create_directories(f.source(name) / "sub");
          write(f.source(name) / "sub/new", "incoming");
        } else if (kind == 3) {
          fs::create_symlink("missing-new", f.source(name));
        } else {
          write(f.source(name), "incoming");
        }
        if (kind == 1 || kind == 0) {
          fs::create_directories(f.destination(name) / "sub");
          write(f.destination(name) / "sub/old", "previous");
          fs::create_symlink("missing-old-child", f.destination(name) / "sub/link");
        } else if (kind == 3) {
          fs::create_symlink("missing-old", f.destination(name));
        } else {
          write(f.destination(name), "previous");
        }
        struct stat source{}, previous{};
        TEST_CHECK(::lstat(f.source(name).c_str(), &source) == 0);
        TEST_CHECK(::lstat(f.destination(name).c_str(), &previous) == 0);
        pump.run(service, {location(f.source(name))}, f.destination(""), TransferAction::Move, [](const auto&) {
          return TransferConflictChoice::Replace;
        });
        TEST_CHECK(
            service.receipt() && service.results()[0].outcome == TransferOutcome::Moved && !service.results()[0].error
        );
        TEST_CHECK(fs::symlink_status(f.source(name)).type() == fs::file_type::not_found);
        const auto checkIncoming = [&](const fs::path& path) {
          struct stat now{};
          TEST_CHECK(::lstat(path.c_str(), &now) == 0 && now.st_ino == source.st_ino && now.st_dev == source.st_dev);
          if (kind == 1 || kind == 2) {
            TEST_CHECK(read(path / "sub/new") == "incoming");
          } else if (kind == 3) {
            TEST_CHECK(fs::read_symlink(path) == "missing-new");
          } else {
            TEST_CHECK(read(path) == "incoming");
          }
        };
        const auto checkOld = [&] {
          struct stat now{};
          TEST_CHECK(
              ::lstat(f.destination(name).c_str(), &now) == 0
              && now.st_ino == previous.st_ino
              && now.st_mode == previous.st_mode
          );
          if (kind == 1 || kind == 0) {
            TEST_CHECK(read(f.destination(name) / "sub/old") == "previous");
          } else if (kind == 3) {
            TEST_CHECK(fs::read_symlink(f.destination(name)) == "missing-old");
          } else {
            TEST_CHECK(read(f.destination(name)) == "previous");
          }
        };
        for (int cycle = 0; cycle < 3; ++cycle) {
          checkIncoming(f.destination(name));
          pump.replay(service, service.receipt());
          TEST_CHECK(service.receipt() && !service.historyRetired());
          checkIncoming(f.source(name));
          checkOld();
          pump.replay(service, service.receipt());
          TEST_CHECK(service.receipt() && !service.historyRetired());
        }
        if (finishUndone) {
          pump.replay(service, service.receipt());
          checkOld();
          checkIncoming(f.source(name));
        }
        service.takeReceipt().reset();
        pump.until([] { return !luciole::CopyReceipt::cleanupPending(); });
        TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
        if (finishUndone) {
          checkOld();
          checkIncoming(f.source(name));
        } else {
          checkIncoming(f.destination(name));
        }
        for (const auto& entry : fs::recursive_directory_iterator(f.destination(""))) {
          TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
        }
        f.clean();
      }
    }
  }
  void testMoveMergeRecovery(Pump& pump) {
    for (const bool finishUndone : {false, true}) {
      Fixture f;
      luciole::TransferService service;
      fs::create_directories(f.source("tree/sub/new-dir"));
      fs::create_directories(f.source("tree/whole/deep"));
      fs::create_directories(f.source("tree/empty"));
      fs::create_directories(f.destination("tree/sub"));
      fs::create_directories(f.destination("tree/empty"));
      write(f.source("tree/sub/conflict"), "incoming");
      write(f.source("tree/sub/new-dir/new"), "new");
      write(f.source("tree/whole/deep/value"), "whole");
      write(f.source("loose"), "loose");
      write(f.destination("tree/sub/conflict"), "old");
      write(f.destination("tree/keep"), "keep");
      TEST_CHECK(::chmod(f.source("tree").c_str(), 0750) == 0);
      struct stat root{}, sub{}, empty{}, destination{};
      TEST_CHECK(::lstat(f.source("tree").c_str(), &root) == 0);
      TEST_CHECK(::lstat(f.source("tree/sub").c_str(), &sub) == 0);
      TEST_CHECK(::lstat(f.source("tree/empty").c_str(), &empty) == 0);
      TEST_CHECK(::lstat(f.destination("tree").c_str(), &destination) == 0);
      pump.run(
          service, {location(f.source("tree")), location(f.source("loose"))}, f.destination(""), TransferAction::Move,
          [](const auto& conflict) {
            return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
          }
      );
      if (!service.receipt()) {
        std::cerr << service.report() << '\n';
      }
      TEST_CHECK(service.receipt() && !fs::exists(f.source("tree")) && !fs::exists(f.source("loose")));
      write(f.destination("tree/later"), "later");
      write(f.destination("tree/keep"), "edited keep");
      for (int cycle = 0; cycle < 3; ++cycle) {
        pump.replay(service, service.receipt());
        if (!service.receipt()) {
          std::cerr << service.report() << '\n';
        }
        TEST_CHECK(service.receipt() && !service.historyRetired());
        struct stat now{};
        TEST_CHECK(
            ::lstat(f.source("tree").c_str(), &now) == 0 && now.st_ino == root.st_ino && now.st_mode == root.st_mode
        );
        TEST_CHECK(::lstat(f.source("tree/sub").c_str(), &now) == 0 && now.st_ino == sub.st_ino);
        TEST_CHECK(::lstat(f.source("tree/empty").c_str(), &now) == 0 && now.st_ino == empty.st_ino);
        TEST_CHECK(
            read(f.source("tree/sub/conflict")) == "incoming" && read(f.destination("tree/sub/conflict")) == "old"
        );
        TEST_CHECK(
            read(f.source("tree/sub/new-dir/new")) == "new" && read(f.source("tree/whole/deep/value")) == "whole"
        );
        TEST_CHECK(read(f.source("loose")) == "loose");
        TEST_CHECK(read(f.destination("tree/later")) == "later" && read(f.destination("tree/keep")) == "edited keep");
        pump.replay(service, service.receipt());
        if (!service.receipt()) {
          std::cerr << service.report() << '\n';
        }
        TEST_CHECK(service.receipt() && !service.historyRetired() && !fs::exists(f.source("tree")));
        TEST_CHECK(read(f.destination("tree/sub/conflict")) == "incoming");
      }
      if (finishUndone) {
        pump.replay(service, service.receipt());
        TEST_CHECK(service.receipt());
      }
      service.takeReceipt().reset();
      pump.until([] { return !luciole::CopyReceipt::cleanupPending(); });
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
      struct stat now{};
      TEST_CHECK(::lstat(f.destination("tree").c_str(), &now) == 0 && now.st_ino == destination.st_ino);
      TEST_CHECK(read(f.destination("tree/later")) == "later" && read(f.destination("tree/keep")) == "edited keep");
      for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
        TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
      }
      f.clean();
    }
  }
  void testMoveRecoveryGuards(Pump& pump) {
    for (int variant = 0; variant < 6; ++variant) {
      Fixture f;
      {
        luciole::TransferService service;
        fs::create_directories(f.source("tree/sub"));
        fs::create_directories(f.destination("tree/sub"));
        write(f.source("tree/sub/item"), "new");
        write(f.destination("tree/sub/item"), "old");
        write(f.destination("tree/keep"), "keep");
        struct stat old{};
        TEST_CHECK(::lstat(f.destination("tree/sub/item").c_str(), &old) == 0);
        pump.run(service, {location(f.source("tree"))}, f.destination(""), TransferAction::Move, [](const auto& c) {
          return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        });
        TEST_CHECK(service.receipt());
        const auto original = service.receipt();
        const auto previous = retainedItem(f, old);
        if (variant == 0) {
          fs::create_directory(f.source("tree"));
          write(f.source("tree/foreign"), "foreign");
        }
        if (variant == 1) {
          write(previous, "edited old");
        }
        if (variant == 2) {
          write(f.destination("tree/sub/item"), "edited new");
        }
        if (variant == 3) {
          fs::rename(f.root / "source", f.root / "held-source");
          fs::create_directory(f.root / "source");
        }
        if (variant >= 4) {
          pump.replay(service, service.receipt());
          TEST_CHECK(service.receipt());
          if (variant == 4) {
            write(f.source("tree/unrecorded"), "new child");
          } else {
            pump.replay(service, original);
            TEST_CHECK(service.historyRetired() && !service.receipt());
            TEST_CHECK(read(f.source("tree/sub/item")) == "new" && read(f.destination("tree/sub/item")) == "old");
          }
        }
        if (variant < 5) {
          pump.replay(service, service.receipt());
          TEST_CHECK(!service.receipt());
          if (variant == 0) {
            TEST_CHECK(!service.historyRetired() && fs::exists(f.source("tree/foreign")));
            fs::remove_all(f.source("tree"));
            pump.replay(service, original);
            TEST_CHECK(service.receipt() && read(f.source("tree/sub/item")) == "new");
          } else {
            TEST_CHECK(service.historyRetired());
          }
        }
        if (variant == 1) {
          TEST_CHECK(read(previous) == "edited old" && read(f.destination("tree/sub/item")) == "new");
        }
        if (variant == 2) {
          TEST_CHECK(read(previous) == "old" && read(f.destination("tree/sub/item")) == "edited new");
        }
        if (variant == 3) {
          TEST_CHECK(fs::is_empty(f.root / "source") && read(f.destination("tree/sub/item")) == "new");
        }
        if (variant == 4) {
          TEST_CHECK(read(f.source("tree/unrecorded")) == "new child" && read(f.source("tree/sub/item")) == "new");
        }
        TEST_CHECK(read(f.destination("tree/keep")) == "keep");
      }
      drainHistoryCleanup();
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      if (variant > 0 && variant < 4) {
        TEST_CHECK(!errors.empty());
      } else {
        TEST_CHECK(errors.empty());
      }
      f.clean();
    }
    // An empty merge still removes a source container and is one reversible move.
    Fixture f;
    luciole::TransferService service;
    fs::create_directory(f.source("empty"));
    fs::create_directory(f.destination("empty"));
    struct stat original{};
    TEST_CHECK(::lstat(f.source("empty").c_str(), &original) == 0);
    pump.run(service, {location(f.source("empty"))}, f.destination(""), TransferAction::Move, [](const auto&) {
      return TransferConflictChoice::Merge;
    });
    TEST_CHECK(service.receipt() && service.receipt()->size() == 1);
    pump.replay(service, service.receipt());
    struct stat restored{};
    TEST_CHECK(
        service.receipt() && ::lstat(f.source("empty").c_str(), &restored) == 0 && restored.st_ino == original.st_ino
    );
    pump.replay(service, service.receipt());
    TEST_CHECK(service.receipt() && !fs::exists(f.source("empty")));
  }
  void testMoveRetentionHandoffFailure() {
    Fixture f;
    write(f.source("item"), "incoming");
    fs::create_directories(f.destination("item/sub"));
    write(f.destination("item/sub/old"), "previous");
    auto from = luciole::checkedFd(::open(f.source("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto to = luciole::checkedFd(::open(f.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    const auto source = luciole::transfer::info(from.get(), "item");
    luciole::transfer::Source captured{
        0, location(f.source("item")), std::move(from), "item", source, f.source("").native(), {}
    };
    captured.parentMetadata = luciole::statFd(captured.parent.get());
    auto destination = std::make_shared<const luciole::transfer::Destination>(
        luciole::transfer::Destination{location(f.destination("")), luciole::statFd(to.get()), {}}
    );
    luciole::transfer::Node node(std::move(captured), destination, luciole::TransferResult(location(f.source("item"))));
    std::atomic<std::uint64_t> bytes{0};
    luciole::transfer::Work work({}, bytes, [](const auto&, const auto&, const auto&, const auto&, bool) {
      return TransferConflictChoice::Replace;
    });
    work.prepareMove = [&](const auto& item, const auto& target, int parent) {
      std::size_t remaining = 32;
      auto proof =
          luciole::MoveEffect::prepareReplacement(item.location, target, item.parent.get(), parent, remaining, {});
      write(f.destination("item/sub/old"), "changed previous");
      return proof;
    };
    work.recordPreparedMove = [](const auto& proof) { (void)proof->publishedReplacement(); };
    luciole::transfer::execute(node, TransferAction::Move, work, false);
    TEST_CHECK(node.result.outcome == TransferOutcome::Partial && node.result.error && !node.result.retryable);
    TEST_CHECK(read(f.destination("item")) == "incoming" && read(f.source("item/sub/old")) == "changed previous");
    TEST_CHECK(node.result.error->message.contains("original source"));
    f.clean();
  }
  void testMoveReplacementCancellation(Pump& pump) {
    Fixture f;
    {
      luciole::TransferService service;
      std::vector<luciole::Location> sources;
      for (int n = 0; n < 128; ++n) {
        const auto name = std::to_string(n);
        write(f.source(name), "incoming:" + name);
        write(f.destination(name), "previous:" + name);
        sources.push_back(location(f.source(name)));
      }
      pump.run(service, sources, f.destination(""), TransferAction::Move, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      auto receipt = service.receipt();
      TEST_CHECK(receipt && service.replay(receipt));
      service.cancel();
      pump.until([&] { return !service.busy(); });
      if (!service.historyRetired()) {
        if (!service.receipt()) {
          pump.replay(service, receipt);
        } else {
          receipt = service.receipt();
          pump.replay(service, receipt);
        }
      }
      if (service.receipt()) {
        // Return to the forward state before testing a cancellation after an actual effect.
        if (fs::exists(f.source("0"))) {
          pump.replay(service, service.receipt());
        }
        receipt = service.receipt();
        TEST_CHECK(service.replay(receipt));
        pump.until([&] { return service.completed() > 0 || !service.busy(); });
        service.cancel();
        pump.until([&] { return !service.busy(); });
      }
      const auto verifyVersion = [&](const std::string& name) {
        if (fs::exists(f.source(name))) {
          TEST_CHECK(read(f.source(name)) == "incoming:" + name && read(f.destination(name)) == "previous:" + name);
        } else {
          TEST_CHECK(read(f.destination(name)) == "incoming:" + name);
          bool previous = false;
          for (const auto& child : fs::directory_iterator(f.destination(""))) {
            if (child.path().filename().native().starts_with(".luciole-create-")
                && read(child.path() / "item") == "previous:" + name) {
              previous = true;
              break;
            }
          }
          TEST_CHECK(previous);
        }
      };
      for (int n = 0; n < 128; ++n) {
        verifyVersion(std::to_string(n));
      }
      if (service.historyRetired()) {
        TEST_CHECK(!service.receipt() && service.report().contains(".luciole-create-"));
      }
    }
    drainHistoryCleanup();
    const auto errors = luciole::CopyReceipt::takeCleanupErrors();
    for (const auto& error : errors) {
      TEST_CHECK(error.message.contains("inspection"));
    }
  }
  void testMoveRecoveryAliasesAndChains(Pump& pump) {
    Fixture f;
    {
      luciole::TransferService service;
      write(f.source("item"), "incoming");
      write(f.destination("item"), "aliased previous");
      fs::create_hard_link(f.destination("item"), f.root / "alias");
      pump.run(service, {location(f.source("item"))}, f.destination(""), TransferAction::Move, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      TEST_CHECK(service.receipt() && service.results()[0].outcome == TransferOutcome::Moved);
      TEST_CHECK(read(f.destination("item")) == "incoming" && read(f.root / "alias") == "aliased previous");
      fs::create_directories(f.source("one"));
      fs::create_directories(f.source("two"));
      write(f.source("one/item"), "first");
      write(f.source("two/item"), "second");
      struct stat original{}, first{};
      TEST_CHECK(::lstat(f.destination("item").c_str(), &original) == 0);
      TEST_CHECK(::lstat(f.source("one/item").c_str(), &first) == 0);
      pump.run(
          service, {location(f.source("one/item")), location(f.source("two/item"))}, f.destination(""),
          TransferAction::Move, [](const auto&) { return TransferConflictChoice::Replace; }
      );
      TEST_CHECK(service.receipt() && read(f.destination("item")) == "second");
      for (int cycle = 0; cycle < 3; ++cycle) {
        pump.replay(service, service.receipt());
        TEST_CHECK(service.receipt() && read(f.destination("item")) == "incoming");
        TEST_CHECK(read(f.source("one/item")) == "first" && read(f.source("two/item")) == "second");
        pump.replay(service, service.receipt());
        TEST_CHECK(service.receipt() && read(f.destination("item")) == "second");
        TEST_CHECK(!fs::exists(f.source("one/item")) && !fs::exists(f.source("two/item")));
      }
    }
    drainHistoryCleanup();
    const auto errors = luciole::CopyReceipt::takeCleanupErrors();
    TEST_CHECK(errors.empty());
    f.clean();
  }
  void testMoveHistory(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    const auto raw = std::string("raw-") + static_cast<char>(0xff);
    const std::vector<std::string> names{"file 文.txt", "folder", "broken", raw};
    write(f.source(names[0]), "original");
    fs::create_directories(f.source("folder/sub"));
    write(f.source("folder/sub/inside"), "nested");
    fs::create_symlink("absent", f.source("broken"));
    write(f.source(raw), "raw");
    std::vector<luciole::Location> sources;
    sources.reserve(names.size());
    for (const auto& name : names) {
      sources.push_back(location(f.source(name)));
    }
    pump.run(service, sources, f.root / "destination", TransferAction::Move);
    TEST_CHECK(service.receipt() && !service.historyRetired());
    write(f.destination("folder/sub/inside"), "edited nested");
    for (int cycle = 0; cycle < 3; ++cycle) {
      pump.replay(service, service.receipt());
      TEST_CHECK(service.receipt() && !service.historyRetired() && service.completed() == names.size());
      TEST_CHECK(read(f.source(names[0])) == "original" && read(f.source(raw)) == "raw");
      TEST_CHECK(
          read(f.source("folder/sub/inside")) == "edited nested" && fs::read_symlink(f.source("broken")) == "absent"
      );
      TEST_CHECK(fs::is_empty(f.root / "destination"));
      pump.replay(service, service.receipt());
      TEST_CHECK(service.receipt() && !service.historyRetired());
      TEST_CHECK(read(f.destination(names[0])) == "original" && read(f.destination(raw)) == "raw");
      TEST_CHECK(read(f.destination("folder/sub/inside")) == "edited nested");
      TEST_CHECK(fs::read_symlink(f.destination("broken")) == "absent" && fs::is_empty(f.root / "source"));
    }
    TEST_CHECK(!service.retryFailed() && !service.replay({}));
    f.clean();
  }
  void testMoveHistoryGuards(Pump& pump) {
    for (int scenario = 0; scenario < 5; ++scenario) {
      Fixture f;
      luciole::TransferService service;
      write(f.source("a"), "A");
      write(f.source("b"), "B");
      pump.run(
          service, {location(f.source("a")), location(f.source("b"))}, f.root / "destination", TransferAction::Move
      );
      const auto receipt = service.receipt();
      TEST_CHECK(receipt);
      if (scenario == 0) {
        fs::create_symlink("missing", f.source("b"));
      } else if (scenario == 1) {
        const auto stamp = test::fileStamp(f.destination("b"));
        write(f.destination("b"), "X");
        test::restoreTimesAfterEdit(f.destination("b"), stamp);
      } else if (scenario == 2) {
        fs::rename(f.destination("b"), f.destination("held"));
        write(f.destination("b"), "foreign");
      } else if (scenario == 3) {
        fs::rename(f.root / "source", f.root / "held-source");
        fs::create_directory(f.root / "source");
      } else {
        fs::rename(f.root / "destination", f.root / "held-destination");
        fs::create_directory(f.root / "destination");
      }
      pump.replay(service, receipt);
      TEST_CHECK(!service.receipt() && service.results().size() == 2);
      TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
        return result.outcome == TransferOutcome::Failed && !result.retryable;
      }));
      TEST_CHECK(service.historyRetired() == (scenario != 0));
      TEST_CHECK(!fs::exists(f.source("a")));
      TEST_CHECK(read((scenario == 4 ? f.root / "held-destination/a" : f.destination("a"))) == "A");
      if (scenario == 0) {
        TEST_CHECK(fs::read_symlink(f.source("b")) == "missing");
        TEST_CHECK(fs::remove(f.source("b")));
        pump.replay(service, receipt);
        TEST_CHECK(service.receipt() && read(f.source("a")) == "A" && read(f.source("b")) == "B");
      } else if (scenario == 1) {
        TEST_CHECK(read(f.destination("b")) == "X");
      } else if (scenario == 2) {
        TEST_CHECK(read(f.destination("b")) == "foreign" && read(f.destination("held")) == "B");
      }
    }
  }
  void testMoveHistoryAliasesAndNames(Pump& pump) {
    Fixture f;
    write(f.source("a"), "alias");
    fs::create_hard_link(f.source("a"), f.source("b"));
    write(f.destination("a"), "existing");
    luciole::TransferService service;
    pump.run(
        service, {location(f.source("a")), location(f.source("b"))}, f.root / "destination", TransferAction::Move,
        [](const auto&) { return TransferConflictChoice::KeepBoth; }
    );
    TEST_CHECK(service.receipt() && fs::equivalent(f.destination("a (1)"), f.destination("b")));
    for (int cycle = 0; cycle < 3; ++cycle) {
      pump.replay(service, service.receipt());
      TEST_CHECK(service.receipt() && fs::equivalent(f.source("a"), f.source("b")));
      TEST_CHECK(read(f.destination("a")) == "existing");
      pump.replay(service, service.receipt());
      TEST_CHECK(service.receipt() && fs::equivalent(f.destination("a (1)"), f.destination("b")));
    }
    pump.replay(service, service.receipt());
    pump.run(
        service, {location(f.source("a")), location(f.source("a"))}, f.root / "destination", TransferAction::Move,
        [](const auto&) { return TransferConflictChoice::KeepBoth; }
    );
    TEST_CHECK(service.receipt() && service.results()[1].outcome == TransferOutcome::Skipped);
    pump.replay(service, service.receipt());
    TEST_CHECK(service.receipt() && read(f.source("a")) == "alias");
  }
  void testMoveHistoryInterruption(Pump& pump) {
    for (const bool collision : {false, true}) {
      Fixture f;
      luciole::TransferService service;
      constexpr std::size_t count = 256;
      std::vector<luciole::Location> sources;
      for (std::size_t i = 0; i < count; ++i) {
        write(f.source(std::to_string(i)), std::to_string(i));
        sources.push_back(location(f.source(std::to_string(i))));
      }
      pump.run(service, sources, f.destination(""), TransferAction::Move);
      const auto receipt = service.receipt();
      TEST_CHECK(receipt);
      luciole::CancelToken token;
      token.cancel();
      std::atomic<std::size_t> completed{0};
      const auto cancelled = receipt->reverse(token, completed);
      TEST_CHECK(!cancelled.receipt && !cancelled.retireHistory && completed.load() == count);
      TEST_CHECK(std::ranges::all_of(cancelled.results, [](const auto& result) {
        return result.outcome == TransferOutcome::Cancelled;
      }));
      token = luciole::CancelToken{};
      completed.store(0);
      std::jthread interrupt([&](const std::stop_token& stop) {
        while (!stop.stop_requested() && completed.load() == 0) {
          std::this_thread::yield();
        }
        if (!stop.stop_requested() && completed.load() < count) {
          if (collision) {
            const int occupied =
                ::open(f.source(std::to_string(count - 1)).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
            if (occupied >= 0) {
              TEST_CHECK(::write(occupied, "occupied", 8) == 8);
              TEST_CHECK(::close(occupied) == 0);
            } else {
              TEST_CHECK(errno == EEXIST);
            }
          } else {
            token.cancel();
          }
        }
      });
      const auto result = receipt->reverse(token, completed);
      interrupt.request_stop();
      interrupt.join();
      TEST_CHECK(completed.load() == count && result.results.size() == count);
      std::size_t moved = 0;
      for (std::size_t i = 0; i < count; ++i) {
        const auto& item = result.results[i];
        const auto name = std::to_string(i);
        if (item.outcome == TransferOutcome::Moved) {
          ++moved;
          TEST_CHECK(read(f.source(name)) == name && !fs::exists(f.destination(name)));
        } else {
          TEST_CHECK(read(f.destination(name)) == name);
          TEST_CHECK(
              !fs::exists(f.source(name)) || (collision && i == count - 1 && read(f.source(name)) == "occupied")
          );
          TEST_CHECK(item.error);
        }
      }
      TEST_CHECK(moved > 0);
      TEST_CHECK(moved == count ? result.receipt != nullptr : result.retireHistory && !result.receipt);
      f.clean();
    }
  }
  void testTransferHistoryBounds(Pump& pump) {
    Fixture f;
    std::vector<luciole::Location> sources;
    for (int i = 0; i < 100; ++i) {
      const auto name = std::to_string(i);
      write(f.source(name), name);
      sources.push_back(location(f.source(name)));
    }
    struct LimitGuard {
      struct rlimit previous{};
      LimitGuard() {
        TEST_CHECK(::getrlimit(RLIMIT_NOFILE, &previous) == 0);
        const struct rlimit limited{std::min<rlim_t>(previous.rlim_cur, 192), previous.rlim_max};
        TEST_CHECK(::setrlimit(RLIMIT_NOFILE, &limited) == 0);
      }
      ~LimitGuard() { TEST_CHECK(::setrlimit(RLIMIT_NOFILE, &previous) == 0); }
    } guard;
    luciole::TransferService service;
    pump.run(service, sources, f.root / "destination", TransferAction::Copy);
    TEST_CHECK(!service.copyReceipt());
    TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
      return result.outcome == TransferOutcome::Copied;
    }));
    for (int i = 0; i < 100; ++i) {
      TEST_CHECK(read(f.destination(std::to_string(i))) == std::to_string(i));
      TEST_CHECK(fs::remove(f.destination(std::to_string(i))));
    }
    pump.run(service, sources, f.root / "destination", TransferAction::Move);
    TEST_CHECK(!service.receipt());
    TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
      return result.outcome == TransferOutcome::Moved;
    }));
    for (int i = 0; i < 100; ++i) {
      TEST_CHECK(read(f.destination(std::to_string(i))) == std::to_string(i));
    }
  }
  struct MountedFixture {
    Fixture storage, aliases;
    MountedFixture() {
      bind(storage.source(""), aliases.source(""));
      bind(storage.destination(""), aliases.destination(""));
    }
    ~MountedFixture() {
      // Owned mount bindings must outlive deferred history cleanup from the finished service.
      drainHistoryCleanup();
      TEST_CHECK(::umount2(aliases.destination("").c_str(), MNT_DETACH) == 0);
      TEST_CHECK(::umount2(aliases.source("").c_str(), MNT_DETACH) == 0);
    }
    static void bind(const fs::path& original, const fs::path& target) {
      TEST_CHECK(::mount(original.c_str(), target.c_str(), nullptr, MS_BIND, nullptr) == 0);
    }
    static void rebind(const fs::path& original, const fs::path& target) {
      TEST_CHECK(::umount2(target.c_str(), MNT_DETACH) == 0);
      bind(original, target);
    }
  };
  void testMountedRemoval(Pump& pump) {
    Fixture f;
    const auto foreign = f.root / "foreign";
    fs::create_directory(foreign);
    write(foreign / "keep", "mounted");
    const auto nested = f.source("tree/nested");
    fs::create_directories(nested);
    MountedFixture::bind(foreign, nested);
    const auto from = luciole::transfer::directory(AT_FDCWD, f.source("").native());
    const auto to = luciole::transfer::directory(AT_FDCWD, f.destination("").native());
    std::atomic<std::uint64_t> bytes{0};
    luciole::transfer::CopyWork work({}, bytes);
    const auto tree = luciole::transfer::copyTree(from.get(), "tree", to.get(), "copy", work, 0);
    try {
      luciole::transfer::removeSource(from.get(), tree, work);
      TEST_CHECK(false);
    } catch (const luciole::FileErrorException& error) {
      TEST_CHECK(error.error().kind == luciole::FileErrorKind::NotMounted);
    }
    TEST_CHECK(read(foreign / "keep") == "mounted");

    luciole::ProviderTransfer provider(
        {{location(f.source("tree"))}, location(f.destination("")), TransferAction::Move}
    );
    std::atomic<std::size_t> completed{0};
    const auto results = provider.run({}, bytes, completed, [](const auto&) { return TransferConflictChoice::Cancel; });
    TEST_CHECK(results.front().outcome == TransferOutcome::Partial && results.front().error);
    TEST_CHECK(results.front().error->kind == luciole::FileErrorKind::NotMounted);
    TEST_CHECK(read(foreign / "keep") == "mounted");

    // Even a cleanup that ultimately fails to rmdir a mount point must not chmod or empty it first.
    fs::permissions(foreign, fs::perms::owner_read | fs::perms::owner_exec);
    try {
      luciole::transfer::removeTemporary(from.get(), "tree", work);
      TEST_CHECK(false);
    } catch (const luciole::FileErrorException& error) {
      TEST_CHECK(error.error().kind == luciole::FileErrorKind::Changed);
    }
    TEST_CHECK(fs::status(foreign).permissions() == (fs::perms::owner_read | fs::perms::owner_exec));
    TEST_CHECK(read(foreign / "keep") == "mounted");
    TEST_CHECK(::umount2(nested.c_str(), MNT_DETACH) == 0);

    // Attach a mount inside an abandoned stage while the helper still owns its output.
    write(f.source("large"), patternedBytes(luciole::transfer::kInitialPaceWindow));
    std::binary_semaphore entered{0}, release{0};
    luciole::TransferService service(
        {.removable = [](int, dev_t) { return true; },
         .syncRange =
             [&](int, std::uint64_t, std::uint64_t) {
               entered.release();
               release.acquire();
               return 0;
             },
         .allowClone = false}
    );
    TEST_CHECK(service.start({{location(f.source("large"))}, location(f.destination("")), TransferAction::Copy}));
    TEST_CHECK(entered.try_acquire_for(std::chrono::seconds(5)));
    service.cancel();
    pump.until([&] { return !service.busy(); });
    TEST_CHECK(luciole::transfer::cleanupPending());
    fs::path mount;
    for (const auto& entry : fs::directory_iterator(f.destination(""))) {
      if (entry.path().filename().native().starts_with(".luciole-transfer-")) {
        mount = entry.path() / "nested";
      }
    }
    TEST_CHECK(!mount.empty() && fs::create_directory(mount));
    MountedFixture::bind(foreign, mount);
    release.release();
    drainHistoryCleanup();
    TEST_CHECK(!luciole::transfer::takeCleanupErrors().empty());
    TEST_CHECK(fs::status(foreign).permissions() == (fs::perms::owner_read | fs::perms::owner_exec));
    TEST_CHECK(read(foreign / "keep") == "mounted");
    TEST_CHECK(::umount2(mount.c_str(), MNT_DETACH) == 0);
    fs::permissions(foreign, fs::perms::owner_all);
  }
  void testDetachedStagePath() {
    MountedFixture f;
    const auto target =
        luciole::checkedFd(::open(f.aliases.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    luciole::CreationStage stage(target.get(), false);
    const auto original = stage.recoveryPath();
    TEST_CHECK(original.starts_with((f.aliases.root / "destination").native() + "/.luciole-create-"));
    fs::create_directory(f.storage.root / "foreign");
    MountedFixture::rebind(f.storage.root / "foreign", f.aliases.destination(""));
    TEST_CHECK(stage.recoveryPath() == original);
    MountedFixture::rebind(f.storage.destination(""), f.aliases.destination(""));
    TEST_CHECK(stage.recoveryPath() == original && fs::is_directory(fs::path(original).parent_path()));
  }
  void testMountedMoveHistory(Pump& pump, bool reverseDirection) {
    MountedFixture f;
    const auto from = reverseDirection ? f.aliases.source("") : f.storage.source("");
    const auto to = reverseDirection ? f.storage.destination("") : f.aliases.destination("");
    const auto sourceFd = luciole::checkedFd(::open(from.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    const auto targetFd = luciole::checkedFd(::open(to.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    TEST_CHECK(luciole::statFd(sourceFd.get()).st_dev == luciole::statFd(targetFd.get()).st_dev);
    TEST_CHECK(!luciole::sameMount(sourceFd.get(), targetFd.get()));
    write(from / "probe", "probe");
    TEST_CHECK(::syscall(SYS_renameat2, sourceFd.get(), "probe", targetFd.get(), "probe", RENAME_NOREPLACE) == -1);
    TEST_CHECK(errno == EXDEV && fs::exists(from / "probe") && !fs::exists(to / "probe"));
    fs::remove(from / "probe");
    fs::create_directories(from / "tree/sub/empty");
    fs::create_directories(to / "tree/sub/empty");
    fs::create_directories(from / "whole/deep");
    fs::create_directories(to / "inbox");
    write(from / "tree/sub/value", "merged payload");
    write(to / "tree/sub/value", "merged predecessor");
    write(to / "tree/sub/keep", "destination only");
    write(from / "whole/deep/file", "whole folder payload");
    write(from / "plain", "copied payload");
    write(to / "plain", "native payload");
    // The native source aliases a predecessor retained by the copied branch of the same job.
    fs::create_hard_link(to / "plain", to / "inbox/native");
    write(to / "native", "native predecessor");
    const auto raw = std::string("raw-") + static_cast<char>(0xff);
    write(from / raw, "raw payload");
    fs::create_symlink("missing", from / "broken");
    struct stat tree{}, previous{}, native{}, container{};
    TEST_CHECK(::stat((from / "tree").c_str(), &tree) == 0);
    TEST_CHECK(::stat((to / "plain").c_str(), &previous) == 0);
    TEST_CHECK(::stat((to / "inbox/native").c_str(), &native) == 0);
    TEST_CHECK(::stat((to / "tree/sub").c_str(), &container) == 0);
    luciole::TransferService service;
    pump.run(
        service,
        {location(from / "tree"), location(from / "whole"), location(from / "plain"), location(from / raw),
         location(from / "broken"), location(to / "inbox/native")},
        to, TransferAction::Move, [](const auto& conflict) {
          return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        }
    );
    auto receipt = service.takeReceipt();
    TEST_CHECK(receipt && !fs::exists(from / "tree") && read(to / "plain") == "copied payload");
    write(to / "tree/sub/later", "later destination sibling");
    for (int cycle = 0; cycle < 3; ++cycle) {
      pump.replay(service, receipt);
      receipt = service.takeReceipt();
      if (!receipt) {
        for (const auto& result : service.results()) {
          if (result.error) {
            std::println("Mounted Undo: {}", result.error->message);
          }
        }
      }
      TEST_CHECK(receipt && read(from / "plain") == "copied payload" && read(to / "plain") == "native payload");
      TEST_CHECK(read(from / "whole/deep/file") == "whole folder payload");
      TEST_CHECK(
          read(from / "tree/sub/value") == "merged payload" && read(to / "tree/sub/value") == "merged predecessor"
      );
      TEST_CHECK(read(from / raw) == "raw payload" && fs::read_symlink(from / "broken") == "missing");
      struct stat actual{};
      TEST_CHECK(::stat((from / "tree").c_str(), &actual) == 0 && luciole::sameIdentity(tree, actual));
      TEST_CHECK(::stat((to / "plain").c_str(), &actual) == 0 && luciole::sameIdentity(previous, actual));
      TEST_CHECK(::stat((to / "inbox/native").c_str(), &actual) == 0 && luciole::sameIdentity(native, actual));
      TEST_CHECK(read(to / "native") == "native predecessor");
      pump.replay(service, receipt);
      receipt = service.takeReceipt();
      TEST_CHECK(receipt && !fs::exists(from / "tree") && !fs::exists(to / "inbox/native"));
      TEST_CHECK(read(to / "plain") == "copied payload" && read(to / "native") == "native payload");
      TEST_CHECK(
          read(to / "tree/sub/keep") == "destination only" && read(to / "tree/sub/later") == "later destination sibling"
      );
      TEST_CHECK(::stat((to / "tree/sub").c_str(), &actual) == 0 && luciole::sameIdentity(container, actual));
    }
    receipt.reset();
    noPrivateMoves(f.storage);
  }
  void testMountedMoveGuards(Pump& pump) {
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
      [&] {
        MountedFixture f;
        const auto from = f.aliases.source(""), to = f.aliases.destination("");
        fs::create_directories(from / "tree/sub");
        fs::create_directories(to / "tree/sub");
        fs::create_directories(to / "inbox");
        write(from / "tree/sub/file", "copied payload");
        write(to / "inbox/native", "native payload");
        luciole::TransferService service;
        pump.run(
            service, {location(from / "tree"), location(to / "inbox/native")}, to, TransferAction::Move,
            [](const auto&) { return TransferConflictChoice::Merge; }
        );
        auto receipt = service.takeReceipt();
        TEST_CHECK(receipt);
        if (scenario == 0) {
          fs::create_directory(from / "tree");
          pump.replay(service, receipt);
          TEST_CHECK(!service.receipt() && !service.historyRetired());
          TEST_CHECK(!fs::exists(to / "inbox/native") && read(to / "native") == "native payload");
          fs::remove(from / "tree");
          luciole::CancelToken cancelled;
          cancelled.cancel();
          std::atomic<std::size_t> completed{0};
          const auto reply = receipt->reverse(cancelled, completed);
          TEST_CHECK(!reply.receipt && !reply.retireHistory && completed.load() == receipt->size());
          pump.replay(service, receipt);
          TEST_CHECK(service.receipt() && read(from / "tree/sub/file") == "copied payload");
          return;
        }
        if (scenario == 1) {
          write(to / "tree/sub/file", "changed destination");
        } else if (scenario == 2) {
          pump.replay(service, receipt);
          receipt = service.takeReceipt();
          TEST_CHECK(receipt);
          write(from / "tree/sub/later", "do not move");
        } else {
          fs::create_directory(f.storage.root / "foreign");
          write(f.storage.root / "foreign/keep", "foreign payload");
          MountedFixture::rebind(f.storage.root / "foreign", scenario == 3 ? to : from);
        }
        pump.replay(service, receipt);
        TEST_CHECK(!service.receipt() && service.historyRetired());
        if (scenario == 2) {
          TEST_CHECK(read(from / "tree/sub/later") == "do not move");
          TEST_CHECK(read(to / "inbox/native") == "native payload" && !fs::exists(to / "native"));
        } else {
          TEST_CHECK(!fs::exists(f.storage.source("tree")));
          TEST_CHECK(
              !fs::exists(f.storage.destination("inbox/native"))
              && read(f.storage.destination("native")) == "native payload"
          );
        }
        if (scenario >= 3) {
          TEST_CHECK(read(f.storage.root / "foreign/keep") == "foreign payload");
          MountedFixture::rebind(
              scenario == 3 ? f.storage.destination("") : f.storage.source(""), scenario == 3 ? to : from
          );
        }
      }();
      drainHistoryCleanup();
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      TEST_CHECK(errors.empty() == (scenario == 0));
    }
  }
  void testMountedNativeParent(Pump& pump, bool reverseDirection) {
    MountedFixture f;
    const auto from = reverseDirection ? f.aliases.source("") : f.storage.source("");
    const auto to = reverseDirection ? f.storage.destination("") : f.aliases.destination("");
    fs::create_directories(to / "inbox/tree/sub");
    fs::create_directories(from / "tree/sub");
    write(to / "inbox/tree/sub/value", "native baseline");
    write(from / "tree/sub/value", "bind-mounted copied child");
    struct stat original{};
    TEST_CHECK(::stat((to / "inbox/tree").c_str(), &original) == 0);
    luciole::TransferService service;
    pump.run(
        service, {location(to / "inbox/tree"), location(from / "tree")}, to, TransferAction::Move,
        [](const auto& conflict) {
          return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        }
    );
    auto receipt = service.takeReceipt();
    TEST_CHECK(receipt);
    for (int cycle = 0; cycle < 2; ++cycle) {
      pump.replay(service, receipt);
      receipt = service.takeReceipt();
      TEST_CHECK(receipt);
      TEST_CHECK(
          read(to / "inbox/tree/sub/value") == "native baseline"
          && read(from / "tree/sub/value") == "bind-mounted copied child"
      );
      struct stat actual{};
      TEST_CHECK(::stat((to / "inbox/tree").c_str(), &actual) == 0 && luciole::sameIdentity(original, actual));
      TEST_CHECK(!fs::exists(to / "tree"));
      pump.replay(service, receipt);
      receipt = service.takeReceipt();
      TEST_CHECK(receipt);
      TEST_CHECK(read(to / "tree/sub/value") == "bind-mounted copied child" && !fs::exists(from / "tree"));
    }
    receipt.reset();
    noPrivateMoves(f.storage);
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string_view(argv[1]) == "--replacement-filesystem") {
    fixtureParent = argv[2];
    TEST_CHECK(fs::is_directory(fixtureParent));
    return runTransferChecks("Transfer move history on " + fixtureParent, [](Pump& pump) {
      testMoveReplacementRecovery(pump);
      testMoveRecoveryGuards(pump);
      testMoveRetentionHandoffFailure();
    });
  }
  if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--mount-history") {
    if (const auto done = enterMountNamespace(argc == 3 && std::string_view(argv[2]) == "--in-mount-ns", argv)) {
      return *done;
    }
    return runTransferChecks("Same-device bind-mount move history", [](Pump& pump) {
      testMountedRemoval(pump);
      testDetachedStagePath();
      testMountedMoveHistory(pump, false);
      testMountedMoveHistory(pump, true);
      testMountedMoveGuards(pump);
      testMountedNativeParent(pump, false);
      testMountedNativeParent(pump, true);
    });
  }
  TEST_CHECK(argc == 1);
  return runTransferChecks("Transfer move history", [](Pump& pump) {
    testMoveReplacementRecovery(pump);
    testMoveMergeRecovery(pump);
    testMoveRecoveryGuards(pump);
    testMoveRetentionHandoffFailure();
    testMoveReplacementCancellation(pump);
    testMoveRecoveryAliasesAndChains(pump);
    testMoveHistory(pump);
    testMoveHistoryGuards(pump);
    testMoveHistoryAliasesAndNames(pump);
    testMoveHistoryInterruption(pump);
    testTransferHistoryBounds(pump);
  });
}
