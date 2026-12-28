#include "fs/cancel_token.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_revisions.h"
#include "operations/history/move_receipt.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"
#include "timestamp_fixture.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
  using namespace test;

  void checkCancelledMoveCleanup(
      Pump& pump, luciole::TransferService& service, const Fixture& fixture, luciole::MoveReplayResult& result,
      std::shared_ptr<const luciole::MoveReceipt>& receipt
  ) {
    std::map<fs::path, struct stat> retained;
    if (result.retireHistory) {
      for (const auto& entry : fs::recursive_directory_iterator(fixture.root)) {
        if (entry.is_directory() && entry.path().filename().native().starts_with(".luciole-create-")) {
          const auto item = entry.path() / "item";
          struct stat stamp{};
          if (::lstat(item.c_str(), &stamp) == 0) {
            retained.emplace(item, stamp);
          } else {
            TEST_CHECK(errno == ENOENT);
          }
        }
      }
    }
    result.receipt.reset();
    receipt.reset();
    dropTransferHistory(pump, service);
    const auto errors = luciole::CopyReceipt::takeCleanupErrors();
    TEST_CHECK(errors.empty() == retained.empty());
    for (const auto& error : errors) {
      TEST_CHECK(std::ranges::any_of(retained, [&](const auto& item) {
        return error.message.contains(item.first.native());
      }));
    }
    for (const auto& [path, before] : retained) {
      struct stat after{};
      TEST_CHECK(::lstat(path.c_str(), &after) == 0 && luciole::sameFileRevision(before, after));
    }
  }
  void testMoveAncestorGenerations(Pump& pump) {
    for (const bool nested : {false, true}) {
      Fixture f;
      luciole::TransferService service;
      std::vector<luciole::Location> sources;
      if (nested) {
        fs::create_directories(f.destination("outer/tree/sub"));
        write(f.destination("outer/tree/sub/item"), "original");
        fs::create_directories(f.source("one/outer/tree/sub"));
        write(f.source("one/outer/tree/sub/item"), "one");
        fs::create_directories(f.source("two/outer"));
        write(f.source("two/outer/tree"), "two");
        fs::create_directories(f.source("three/outer"));
        write(f.source("three/outer/final"), "three");
        for (const char* name : {"one", "two", "three"}) {
          sources.push_back(location(f.source(std::string(name) + "/outer")));
        }
      } else {
        fs::create_directories(f.destination("tree/sub"));
        write(f.destination("tree/sub/item"), "original");
        for (const char* name : {"one", "two", "three", "four"}) {
          fs::create_directories(f.source(std::string(name) + "/tree/sub"));
          write(f.source(std::string(name) + "/tree/sub/item"), name);
          sources.push_back(location(f.source(std::string(name) + "/tree")));
        }
      }
      const auto originalFile = f.destination(nested ? "outer/tree/sub/item" : "tree/sub/item");
      fs::create_hard_link(originalFile, f.root / "alias");
      std::map<fs::path, struct stat> initial;
      for (const auto& entry : fs::recursive_directory_iterator(f.source(""))) {
        initial.emplace(entry.path(), luciole::transfer::info(AT_FDCWD, entry.path().native()));
      }
      pump.run(service, sources, f.destination(""), TransferAction::Move, [&](const auto& c) {
        return !c.canMerge || (nested ? c.source == sources.back() : c.source == sources[1] || c.source == sources[3])
            ? TransferConflictChoice::Replace
            : TransferConflictChoice::Merge;
      });
      if (!service.receipt()) {
        std::println(stderr, "Move generations nested={}: {}", nested, service.report());
      }
      TEST_CHECK(service.receipt());
      for (int cycle = 0; cycle < 3; ++cycle) {
        TEST_CHECK(read(f.destination(nested ? "outer/final" : "tree/sub/item")) == (nested ? "three" : "four"));
        reverseTransfer(pump, service, TransferAction::Move);
        if (!service.receipt()) {
          std::println(stderr, "Move generations Undo nested={}: {}", nested, service.report());
        }
        TEST_CHECK(service.receipt() && fs::equivalent(originalFile, f.root / "alias"));
        for (const auto& [path, stamp] : initial) {
          TEST_CHECK(luciole::sameIdentity(stamp, luciole::transfer::info(AT_FDCWD, path.native())));
        }
        reverseTransfer(pump, service, TransferAction::Move);
        if (!service.receipt()) {
          std::println(stderr, "Move generations Redo nested={}: {}", nested, service.report());
        }
        TEST_CHECK(service.receipt());
      }
      reverseTransfer(pump, service, TransferAction::Move);
      TEST_CHECK(service.receipt());
      dropTransferHistory(pump, service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    }
  }
  void testMoveAncestorGuards(Pump& pump) {
    for (int change = 0; change < 5; ++change) {
      Fixture f;
      {
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        fs::create_directories(f.destination("tree/sub"));
        write(f.destination("tree/sub/item"), "original");
        fs::create_hard_link(f.destination("tree/sub/item"), f.root / "alias");
        pump.run(service, sources, f.destination(""), TransferAction::Move, [&](const auto& c) {
          return c.source == sources.back() || !c.canMerge ? TransferConflictChoice::Replace
                                                           : TransferConflictChoice::Merge;
        });
        TEST_CHECK(service.receipt());
        if (change == 0) {
          write(f.destination("tree/sub/item"), "edited final");
        } else if (change == 1) {
          fs::create_directory(f.source("two/tree"));
        } else if (change == 2) {
          write(f.root / "alias", "edited retained original");
        } else {
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
          write(change == 3 ? f.destination("tree/later") : f.source("three/tree/sub/item"), "later edit");
        }
        const auto receipt = service.receipt();
        reverseTransfer(pump, service, TransferAction::Move);
        if (change == 1) {
          TEST_CHECK(!service.receipt() && !service.historyRetired());
          TEST_CHECK(!fs::exists(f.source("one/tree")) && !fs::exists(f.source("three/tree")));
          fs::remove(f.source("two/tree"));
          pump.replay(service, receipt);
          TEST_CHECK(service.receipt() && fs::equivalent(f.destination("tree/sub/item"), f.root / "alias"));
        } else {
          TEST_CHECK(!service.receipt() && service.historyRetired());
          if (change < 3) {
            TEST_CHECK(!fs::exists(f.source("one/tree")) && !fs::exists(f.source("two/tree")));
          } else {
            TEST_CHECK(read(f.source("one/tree/sub/item")) == "first");
          }
        }
      }
      drainHistoryCleanup();
      (void)luciole::CopyReceipt::takeCleanupErrors();
    }
  }
  void testMoveAncestorCancellation(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    const auto sources = overlappingCopies(f);
    fs::create_directories(f.destination("tree/sub"));
    write(f.destination("tree/sub/item"), "original");
    pump.run(service, sources, f.destination(""), TransferAction::Move, [&](const auto& c) {
      return c.source == sources.back() || !c.canMerge ? TransferConflictChoice::Replace
                                                       : TransferConflictChoice::Merge;
    });
    auto receipt = service.receipt();
    TEST_CHECK(receipt);
    luciole::CancelToken preflight;
    preflight.cancel();
    std::atomic<std::size_t> completed{0};
    auto cancelled = receipt->reverse(preflight, completed);
    TEST_CHECK(!cancelled.receipt && !cancelled.retireHistory && read(f.destination("tree/sub/item")) == "third");
    completed.store(0);
    luciole::CancelToken token;
    std::jthread interrupt([&](const std::stop_token& stop) {
      while (!stop.stop_requested() && completed.load() == 0) {
        std::this_thread::yield();
      }
      token.cancel();
    });
    auto result = receipt->reverse(token, completed);
    interrupt.request_stop();
    interrupt.join();
    for (const std::string value : {"original", "first", "second", "third"}) {
      unsigned count = 0;
      for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
        if (!entry.is_symlink() && entry.is_regular_file() && read(entry.path()) == value) {
          ++count;
        }
      }
      TEST_CHECK(count == 1);
    }
    checkCancelledMoveCleanup(pump, service, f, result, receipt);
  }
  void testMoveAncestorReplacement(Pump& pump) {
    for (int original = 0; original < 4; ++original) {
      for (const bool finishUndone : {false, true}) {
        Fixture f;
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        if (original == 1) {
          write(f.destination("tree"), "original");
        } else if (original >= 2) {
          fs::create_directories(f.destination("tree/sub"));
          write(f.destination("tree/sub/item"), "original");
          write(f.destination("tree/untouched"), "kept");
        }
        if (original) {
          fs::create_hard_link(
              original == 1 ? f.destination("tree") : f.destination("tree/sub/item"), f.root / "alias"
          );
        }
        std::map<fs::path, struct stat> initial;
        for (const auto& entry : fs::recursive_directory_iterator(f.source(""))) {
          initial.emplace(entry.path(), luciole::transfer::info(AT_FDCWD, entry.path().native()));
        }
        std::optional<struct stat> previous;
        if (original) {
          previous = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
        }
        pump.run(service, sources, f.destination(""), TransferAction::Move, [&](const auto& conflict) {
          return conflict.source == sources.back()
                  || !conflict.canMerge
                  || (original != 3 && conflict.source == sources.front())
              ? TransferConflictChoice::Replace
              : TransferConflictChoice::Merge;
        });
        if (!service.receipt()) {
          std::println(stderr, "Move ancestor case {}: {}", original, service.report());
        }
        TEST_CHECK(service.receipt());
        const auto final = luciole::transfer::info(AT_FDCWD, f.destination("tree").native());
        for (int cycle = 0; cycle < 3; ++cycle) {
          TEST_CHECK(read(f.destination("tree/sub/item")) == "third");
          for (const auto& source : sources) {
            TEST_CHECK(!fs::exists(*source.nativePath()));
          }
          reverseTransfer(pump, service, TransferAction::Move);
          if (!service.receipt()) {
            std::println(stderr, "Move ancestor Undo {}: {}", original, service.report());
          }
          TEST_CHECK(service.receipt());
          for (const auto& [path, stamp] : initial) {
            TEST_CHECK(luciole::sameIdentity(stamp, luciole::transfer::info(AT_FDCWD, path.native())));
          }
          TEST_CHECK(read(f.source("one/tree/sub/item")) == "first");
          TEST_CHECK(read(f.source("two/tree/sub/item")) == "second");
          TEST_CHECK(read(f.source("three/tree/sub/item")) == "third");
          if (previous) {
            TEST_CHECK(
                luciole::sameIdentity(*previous, luciole::transfer::info(AT_FDCWD, f.destination("tree").native()))
            );
            TEST_CHECK(
                fs::equivalent(original == 1 ? f.destination("tree") : f.destination("tree/sub/item"), f.root / "alias")
            );
            if (original >= 2) {
              TEST_CHECK(read(f.destination("tree/untouched")) == "kept");
            }
          } else {
            TEST_CHECK(!fs::exists(f.destination("tree")));
          }
          reverseTransfer(pump, service, TransferAction::Move);
          if (!service.receipt()) {
            std::println(stderr, "Move ancestor Redo {}: {}", original, service.report());
          }
          TEST_CHECK(
              service.receipt()
              && luciole::sameIdentity(final, luciole::transfer::info(AT_FDCWD, f.destination("tree").native()))
          );
        }
        if (finishUndone) {
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
        }
        dropTransferHistory(pump, service);
        TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
        for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
          TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
        }
      }
    }
  }
  void testOverlappingMoves(Pump& pump) {
    for (int original = 0; original < 3; ++original) {
      for (const bool finishUndone : {false, true}) {
        Fixture f;
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        std::map<fs::path, struct stat> originals;
        std::map<fs::path, std::string> contents;
        for (const auto& entry : fs::recursive_directory_iterator(f.source(""))) {
          originals.emplace(entry.path(), luciole::transfer::info(AT_FDCWD, entry.path().native()));
          if (entry.is_symlink()) {
            contents.emplace(entry.path(), fs::read_symlink(entry.path()).native());
          } else if (entry.is_regular_file()) {
            contents.emplace(entry.path(), read(entry.path()));
          }
        }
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
        const auto root = f.destination("tree");
        pump.run(service, sources, f.destination(""), TransferAction::Move, [&](const auto& c) {
          return c.canMerge && c.source != sources.front() ? TransferConflictChoice::Merge
                                                           : TransferConflictChoice::Replace;
        });
        if (!service.receipt()) {
          std::println(stderr, "{}", service.report());
        }
        TEST_CHECK(service.receipt());
        const auto rootInode = luciole::transfer::info(AT_FDCWD, root.native());
        for (int cycle = 0; cycle < 3; ++cycle) {
          TEST_CHECK(read(root / "sub/item") == "third" && read(root / "sub/keep") == "untouched");
          TEST_CHECK(
              read(root / "sub/becomes-file") == "new file" && read(root / "sub/becomes-folder/new") == "new folder"
          );
          TEST_CHECK(read(root / "sub/fresh/data") == "fresh data" && read(root / "sub/fresh/added") == "added data");
          TEST_CHECK(fs::read_symlink(root / "sub/link") == "missing-second");
          for (const auto& source : sources) {
            TEST_CHECK(!fs::exists(*source.nativePath()));
          }
          for (const auto& entry : fs::recursive_directory_iterator(root)) {
            TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
          }
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
          for (const auto& [path, value] : originals) {
            const auto now = luciole::transfer::info(AT_FDCWD, path.native());
            TEST_CHECK(luciole::sameIdentity(value, now) && value.st_mode == now.st_mode);
            if (S_ISREG(value.st_mode)) {
              TEST_CHECK(read(path) == contents.at(path));
            }
            if (S_ISLNK(value.st_mode)) {
              TEST_CHECK(fs::read_symlink(path).native() == contents.at(path));
            }
          }
          if (original) {
            TEST_CHECK(fs::equivalent(original == 2 ? root / "old/item" : root, f.root / "alias"));
          } else {
            TEST_CHECK(!fs::exists(root));
          }
          write(f.destination("later-sibling"), "user data");
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(
              service.receipt() && luciole::sameIdentity(rootInode, luciole::transfer::info(AT_FDCWD, root.native()))
          );
          TEST_CHECK(read(f.destination("later-sibling")) == "user data");
        }
        if (finishUndone) {
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
        }
        dropTransferHistory(pump, service);
        TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
        for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
          TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
        }
      }
    }
  }
  void testOverlappingMoveGuards(Pump& pump) {
    for (int change = 0; change < 6; ++change) {
      Fixture f;
      {
        luciole::TransferService service;
        const auto sources = overlappingCopies(f);
        pump.run(service, sources, f.destination(""), TransferAction::Move, [](const auto& c) {
          return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
        });
        TEST_CHECK(service.receipt());
        const auto root = f.destination("tree");
        if (change == 0) {
          write(root / "sub/keep", "user edit");
          test::backdate(root / "sub/keep");
        } else if (change == 1) {
          write(root / "sub/extra", "user addition");
        } else if (change == 2) {
          TEST_CHECK(::chmod((root / "sub").c_str(), 0700) == 0);
        } else if (change == 3) {
          fs::create_directory(f.source("one/tree"));
          auto retry = service.receipt();
          pump.replay(service, retry);
          TEST_CHECK(!service.historyRetired() && read(root / "sub/item") == "third");
          TEST_CHECK(!fs::exists(f.source("two/tree")) && !fs::exists(f.source("three/tree")));
          TEST_CHECK(fs::remove(f.source("one/tree")));
          pump.replay(service, retry);
          retry.reset();
          TEST_CHECK(service.receipt() && read(f.source("one/tree/sub/item")) == "first");
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
          dropTransferHistory(pump, service);
          TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
          continue;
        } else {
          reverseTransfer(pump, service, TransferAction::Move);
          TEST_CHECK(service.receipt());
          write(f.source(change == 4 ? "one/tree/sub/keep" : "two/tree/sub/fresh/extra"), "source edit");
        }
        pump.replay(service, service.receipt());
        TEST_CHECK(!service.receipt() && service.historyRetired());
        TEST_CHECK(change < 4 ? read(root / "sub/item") == "third" : !fs::exists(root));
        if (change < 4) {
          TEST_CHECK(!fs::exists(f.source("one/tree")) && !fs::exists(f.source("two/tree")));
        } else {
          TEST_CHECK(read(f.source("one/tree/sub/item")) == "first" && read(f.source("two/tree/sub/item")) == "second");
        }
      }
      drainHistoryCleanup();
      (void)luciole::CopyReceipt::takeCleanupErrors();
    }
  }
  void testOverlappingMoveCancellation(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    const auto sources = overlappingCopies(f);
    pump.run(service, sources, f.destination(""), TransferAction::Move, [](const auto& c) {
      return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
    });
    auto receipt = service.receipt();
    TEST_CHECK(receipt);
    luciole::CancelToken token;
    std::atomic<std::size_t> completed{0};
    std::jthread interrupt([&](const std::stop_token& stop) {
      while (!stop.stop_requested() && completed.load() == 0) {
        std::this_thread::yield();
      }
      token.cancel();
    });
    auto result = receipt->reverse(token, completed);
    interrupt.request_stop();
    interrupt.join();
    for (const std::string value : {"first", "second", "third"}) {
      unsigned count = 0;
      for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
        if (!entry.is_symlink() && entry.is_regular_file() && read(entry.path()) == value) {
          ++count;
        }
      }
      TEST_CHECK(count == 1);
    }
    checkCancelledMoveCleanup(pump, service, f, result, receipt);
  }
  void testOverlappingMoveProofBudget(Pump& pump) {
    Fixture f;
    {
      luciole::TransferService service;
      fs::create_directories(f.source("one/tree"));
      fs::create_directories(f.source("two/tree/fresh"));
      for (int n = 0; n < 8192; ++n) {
        write(f.source("two/tree/fresh/" + std::to_string(n)), std::to_string(n));
      }
      pump.run(
          service, {location(f.source("one/tree")), location(f.source("two/tree"))}, f.destination(""),
          TransferAction::Move, [](const auto&) { return TransferConflictChoice::Merge; }
      );
      TEST_CHECK(!service.receipt());
      TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
        return result.outcome == TransferOutcome::Moved && !result.error;
      }));
      TEST_CHECK(!fs::exists(f.source("one/tree")) && !fs::exists(f.source("two/tree")));
      TEST_CHECK(read(f.destination("tree/fresh/0")) == "0" && read(f.destination("tree/fresh/8191")) == "8191");
    }
    f.clean();
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    TEST_CHECK(std::ranges::none_of(fs::recursive_directory_iterator(f.root), [](const auto& entry) {
      return entry.path().filename().native().starts_with(".luciole-create-");
    }));
  }
  void testOverlappingEmptyMoves(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    fs::create_directories(f.source("one/tree"));
    fs::create_directories(f.source("two/tree"));
    const auto first = luciole::transfer::info(AT_FDCWD, f.source("one/tree").native());
    const auto second = luciole::transfer::info(AT_FDCWD, f.source("two/tree").native());
    pump.run(
        service, {location(f.source("one/tree")), location(f.source("two/tree"))}, f.destination(""),
        TransferAction::Move, [](const auto&) { return TransferConflictChoice::Merge; }
    );
    TEST_CHECK(service.receipt() && fs::is_empty(f.destination("tree")));
    for (int cycle = 0; cycle < 3; ++cycle) {
      reverseTransfer(pump, service, TransferAction::Move);
      TEST_CHECK(service.receipt() && !fs::exists(f.destination("tree")));
      TEST_CHECK(luciole::sameIdentity(first, luciole::transfer::info(AT_FDCWD, f.source("one/tree").native())));
      TEST_CHECK(luciole::sameIdentity(second, luciole::transfer::info(AT_FDCWD, f.source("two/tree").native())));
      reverseTransfer(pump, service, TransferAction::Move);
      TEST_CHECK(service.receipt() && fs::is_empty(f.destination("tree")));
      TEST_CHECK(luciole::sameIdentity(first, luciole::transfer::info(AT_FDCWD, f.destination("tree").native())));
    }
    dropTransferHistory(pump, service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
  }
} // namespace

int main() {
  return runTransferChecks("Transfer overlapping move", [](Pump& pump) {
    testMoveAncestorReplacement(pump);
    testMoveAncestorGenerations(pump);
    testMoveAncestorGuards(pump);
    testMoveAncestorCancellation(pump);
    testOverlappingMoves(pump);
    testOverlappingMoveGuards(pump);
    testOverlappingMoveCancellation(pump);
    testOverlappingMoveProofBudget(pump);
    testOverlappingEmptyMoves(pump);
  });
}
