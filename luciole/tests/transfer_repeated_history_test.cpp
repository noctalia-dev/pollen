#include "operations/history/copy_receipt.h"
#include "operations/transfer/transfer_service.h"
#include "tests/test_check.h"
#include "timestamp_fixture.h"
#include "transfer_fixture.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <print>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
  using namespace test;

  void testAliasedPreviousTrees(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move, TransferAction::Link}) {
      for (int kind = 0; kind < 3; ++kind) {
        const bool nested = kind == 1;
        for (const bool finishUndone : {false, true}) {
          Fixture f;
          luciole::TransferService service;
          if (kind == 2) {
            write(f.root / "protected", "old shared data");
            fs::create_symlink(f.root / "protected", f.root / "alias");
          } else {
            write(f.root / "alias", "old shared data");
          }
          for (const auto* name : {"a", "b"}) {
            write(f.source(name), std::string("incoming ") + name);
            if (nested) {
              fs::create_directories(f.destination(std::string(name) + "/sub"));
              fs::create_hard_link(f.root / "alias", f.destination(std::string(name) + "/sub/x"));
              fs::create_hard_link(f.root / "alias", f.destination(std::string(name) + "/sub/y"));
            } else {
              fs::create_hard_link(f.root / "alias", f.destination(name));
            }
          }
          pump.run(
              service, {location(f.source("a")), location(f.source("b"))}, f.destination(""), action,
              [](const auto&) { return TransferConflictChoice::Replace; }
          );
          if (!hasTransferHistory(service, action)) {
            std::println(stderr, "{}", service.report());
          }
          TEST_CHECK(hasTransferHistory(service, action));
          for (int cycle = 0; cycle < 3; ++cycle) {
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
            for (const auto* name : {"a", "b"}) {
              const auto restored = nested ? f.destination(std::string(name) + "/sub/x") : f.destination(name);
              TEST_CHECK(fs::equivalent(f.root / "alias", restored));
              if (kind == 2) {
                struct stat outside{}, current{};
                TEST_CHECK(
                    ::lstat((f.root / "alias").c_str(), &outside) == 0
                    && ::lstat(restored.c_str(), &current) == 0
                    && outside.st_ino == current.st_ino
                );
                TEST_CHECK(fs::read_symlink(restored) == f.root / "protected");
              }
              if (nested) {
                TEST_CHECK(fs::equivalent(restored, f.destination(std::string(name) + "/sub/y")));
              }
              if (action == TransferAction::Move) {
                TEST_CHECK(read(f.source(name)) == std::string("incoming ") + name);
              }
            }
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
            TEST_CHECK(read(f.destination("a")) == "incoming a" && read(f.destination("b")) == "incoming b");
          }
          if (finishUndone) {
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
          }
          dropTransferHistory(pump, service);
          TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
          TEST_CHECK(read(f.root / "alias") == "old shared data");
          struct stat after{};
          TEST_CHECK(::lstat((f.root / "alias").c_str(), &after) == 0);
          TEST_CHECK(after.st_nlink == (finishUndone ? (nested ? 5U : 3U) : 1U));
          for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
            TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
          }
        }
      }
    }
  }
  void testAliasMutationGuards(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move, TransferAction::Link}) {
      for (int change = 0; change < 4; ++change) {
        Fixture f;
        {
          luciole::TransferService service;
          write(f.source("a"), "new a");
          write(f.source("b"), "new b");
          write(f.destination("a"), "old");
          TEST_CHECK(::chmod(f.destination("a").c_str(), 0644) == 0);
          write(f.destination("b"), "old b");
          fs::create_hard_link(f.destination("a"), f.root / "alias");
          pump.run(
              service, {location(f.source("a")), location(f.source("b"))}, f.destination(""), action,
              [](const auto&) { return TransferConflictChoice::Replace; }
          );
          TEST_CHECK(hasTransferHistory(service, action));
          struct stat original{};
          TEST_CHECK(::lstat((f.root / "alias").c_str(), &original) == 0);
          if (change == 0) {
            write(f.root / "alias", "new");
            test::restoreTimesAfterEdit(f.root / "alias", original);
          } else if (change == 1) {
            fs::create_hard_link(f.root / "alias", f.root / "extra");
          } else if (change == 2) {
            TEST_CHECK(fs::remove(f.root / "alias"));
          } else {
            TEST_CHECK(::chmod((f.root / "alias").c_str(), 0600) == 0);
          }
          reverseTransfer(pump, service, action);
          TEST_CHECK(!hasTransferHistory(service, action) && service.historyRetired());
          TEST_CHECK(read(f.destination("a")) == "new a" && read(f.destination("b")) == "new b");
          TEST_CHECK(service.report().contains(".luciole-create-"));
          if (action == TransferAction::Move) {
            TEST_CHECK(!fs::exists(f.source("a")) && !fs::exists(f.source("b")));
          }
        }
        drainHistoryCleanup();
        TEST_CHECK(!luciole::CopyReceipt::takeCleanupErrors().empty());
      }
    }
  }
  void testRepeatedTransferVersions(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move, TransferAction::Link}) {
      for (const bool original : {false, true}) {
        for (const bool finishUndone : {false, true}) {
          Fixture f;
          luciole::TransferService service;
          fs::create_directories(f.source("one/item/sub"));
          fs::create_directories(f.source("two"));
          fs::create_directories(f.source("three"));
          write(f.source("one/item/sub/file"), "first folder");
          write(f.source("two/item"), "second file");
          fs::create_symlink("absent-third", f.source("three/item"));
          if (original) {
            write(f.destination("item"), "original");
            fs::create_hard_link(f.destination("item"), f.root / "alias");
          }
          struct stat first{}, second{}, third{};
          TEST_CHECK(::lstat(f.source("one/item").c_str(), &first) == 0);
          TEST_CHECK(::lstat(f.source("two/item").c_str(), &second) == 0);
          TEST_CHECK(::lstat(f.source("three/item").c_str(), &third) == 0);
          pump.run(
              service,
              {location(f.source("one/item")), location(f.source("two/item")), location(f.source("three/item"))},
              f.destination(""), action, [](const auto&) { return TransferConflictChoice::Replace; }
          );
          if (!hasTransferHistory(service, action)) {
            std::println(stderr, "{}", service.report());
          }
          TEST_CHECK(hasTransferHistory(service, action));
          TEST_CHECK(action == TransferAction::Move || service.copyReceipt()->size() == 1);
          const auto checkForward = [&] {
            TEST_CHECK(
                fs::read_symlink(f.destination("item"))
                == (action == TransferAction::Link ? f.source("three/item") : fs::path("absent-third"))
            );
            if (action == TransferAction::Move) {
              TEST_CHECK(
                  !fs::exists(f.source("one/item"))
                  && !fs::exists(f.source("two/item"))
                  && !fs::is_symlink(f.source("three/item"))
              );
            }
          };
          const auto checkUndone = [&] {
            if (original) {
              TEST_CHECK(
                  fs::equivalent(f.destination("item"), f.root / "alias") && read(f.destination("item")) == "original"
              );
            } else {
              TEST_CHECK(fs::symlink_status(f.destination("item")).type() == fs::file_type::not_found);
            }
            TEST_CHECK(
                read(f.source("one/item/sub/file")) == "first folder" && read(f.source("two/item")) == "second file"
            );
            TEST_CHECK(fs::read_symlink(f.source("three/item")) == "absent-third");
            struct stat now{};
            TEST_CHECK(::lstat(f.source("one/item").c_str(), &now) == 0 && now.st_ino == first.st_ino);
            TEST_CHECK(::lstat(f.source("two/item").c_str(), &now) == 0 && now.st_ino == second.st_ino);
            TEST_CHECK(::lstat(f.source("three/item").c_str(), &now) == 0 && now.st_ino == third.st_ino);
          };
          for (int cycle = 0; cycle < 3; ++cycle) {
            checkForward();
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
            checkUndone();
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
          }
          if (finishUndone) {
            reverseTransfer(pump, service, action);
            TEST_CHECK(hasTransferHistory(service, action));
          }
          dropTransferHistory(pump, service);
          TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
          finishUndone ? checkUndone() : checkForward();
          for (const auto& entry : fs::recursive_directory_iterator(f.root)) {
            TEST_CHECK(!entry.path().filename().native().starts_with(".luciole-create-"));
          }
        }
      }
    }
  }
  void testRepeatedMergeLeaves(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move}) {
      Fixture f;
      luciole::TransferService service;
      fs::create_directories(f.source("one/tree/sub"));
      fs::create_directories(f.source("two/tree/sub"));
      fs::create_directories(f.destination("tree/sub"));
      write(f.source("one/tree/sub/item"), "first");
      write(f.source("two/tree/sub/item"), "second");
      write(f.destination("tree/sub/item"), "original");
      write(f.destination("tree/keep"), "keep");
      fs::create_hard_link(f.destination("tree/sub/item"), f.root / "alias");
      pump.run(
          service, {location(f.source("one/tree")), location(f.source("two/tree"))}, f.destination(""), action,
          [](const auto& c) { return c.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace; }
      );
      if (!hasTransferHistory(service, action)) {
        std::println(stderr, "{}", service.report());
      }
      TEST_CHECK(hasTransferHistory(service, action));
      for (int cycle = 0; cycle < 3; ++cycle) {
        reverseTransfer(pump, service, action);
        TEST_CHECK(hasTransferHistory(service, action));
        TEST_CHECK(read(f.source("one/tree/sub/item")) == "first" && read(f.source("two/tree/sub/item")) == "second");
        TEST_CHECK(fs::equivalent(f.destination("tree/sub/item"), f.root / "alias"));
        reverseTransfer(pump, service, action);
        TEST_CHECK(hasTransferHistory(service, action) && read(f.destination("tree/sub/item")) == "second");
        TEST_CHECK(read(f.destination("tree/keep")) == "keep");
      }
      dropTransferHistory(pump, service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty() && read(f.root / "alias") == "original");
    }
  }
  void testIncomingAliasChains(Pump& pump) {
    for (const bool sameAsOld : {false, true}) {
      Fixture f;
      luciole::TransferService service;
      fs::create_directories(f.source("one"));
      fs::create_directories(f.source("two"));
      write(f.source("one/item"), "shared");
      fs::create_hard_link(f.source("one/item"), f.source("two/item"));
      if (sameAsOld) {
        fs::create_hard_link(f.source("one/item"), f.destination("item"));
      } else {
        write(f.destination("item"), "original");
      }
      pump.run(
          service, {location(f.source("one/item")), location(f.source("two/item"))}, f.destination(""),
          TransferAction::Move, [](const auto&) { return TransferConflictChoice::Replace; }
      );
      if (!service.receipt()) {
        std::println(stderr, "{}", service.report());
      }
      TEST_CHECK(service.receipt());
      for (int cycle = 0; cycle < 3; ++cycle) {
        pump.replay(service, service.receipt());
        TEST_CHECK(service.receipt() && fs::equivalent(f.source("one/item"), f.source("two/item")));
        TEST_CHECK(read(f.destination("item")) == (sameAsOld ? "shared" : "original"));
        if (sameAsOld) {
          TEST_CHECK(fs::equivalent(f.source("one/item"), f.destination("item")));
        }
        pump.replay(service, service.receipt());
        TEST_CHECK(service.receipt() && read(f.destination("item")) == "shared");
      }
      dropTransferHistory(pump, service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    }
  }
  void testRepeatedHistoryGuards(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move, TransferAction::Link}) {
      Fixture f;
      luciole::TransferService service;
      fs::create_directories(f.source("one"));
      fs::create_directories(f.source("two"));
      write(f.source("one/item"), "first");
      write(f.source("two/item"), "last");
      write(f.destination("item"), "original");
      fs::create_hard_link(f.destination("item"), f.root / "alias");
      pump.run(
          service, {location(f.source("one/item")), location(f.source("two/item"))}, f.destination(""), action,
          [](const auto&) { return TransferConflictChoice::Replace; }
      );
      TEST_CHECK(hasTransferHistory(service, action));
      if (action == TransferAction::Move) {
        const auto receipt = service.receipt();
        write(f.source("one/item"), "foreign");
        pump.replay(service, receipt);
        TEST_CHECK(!service.receipt() && !service.historyRetired());
        TEST_CHECK(
            read(f.source("one/item")) == "foreign"
            && read(f.destination("item")) == "last"
            && !fs::exists(f.source("two/item"))
        );
        TEST_CHECK(fs::remove(f.source("one/item")));
        pump.replay(service, receipt);
      } else {
        reverseTransfer(pump, service, action);
      }
      TEST_CHECK(hasTransferHistory(service, action) && read(f.destination("item")) == "original");
      if (action == TransferAction::Move) {
        write(f.source("one/item"), "changed first");
        reverseTransfer(pump, service, action);
        TEST_CHECK(!service.receipt() && service.historyRetired());
        TEST_CHECK(
            read(f.source("one/item")) == "changed first"
            && read(f.source("two/item")) == "last"
            && read(f.destination("item")) == "original"
        );
      } else {
        // Source edits after Undo do not alter retained-inode Copy/Link Redo.
        write(f.source("one/item"), "changed first");
        reverseTransfer(pump, service, action);
        TEST_CHECK(hasTransferHistory(service, action) && read(f.destination("item")) == "last");
      }
      dropTransferHistory(pump, service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    }
  }
  void testRepeatedMoveCancellation(Pump& pump) {
    Fixture f;
    {
      luciole::TransferService service;
      std::vector<luciole::Location> sources;
      for (int n = 0; n < 128; ++n) {
        const auto parent = std::to_string(n);
        fs::create_directory(f.source(parent));
        write(f.source(parent + "/item"), "version-" + parent);
        sources.push_back(location(f.source(parent + "/item")));
      }
      write(f.destination("item"), "original");
      pump.run(service, sources, f.destination(""), TransferAction::Move, [](const auto&) {
        return TransferConflictChoice::Replace;
      });
      TEST_CHECK(service.receipt() && service.replay(service.receipt()));
      pump.until([&] { return service.completed() > 0 || !service.busy(); });
      service.cancel();
      pump.until([&] { return !service.busy(); });
      std::map<std::string, int> versions;
      for (const auto& path : fs::recursive_directory_iterator(f.root)) {
        if (path.is_regular_file()) {
          ++versions[read(path.path())];
        }
      }
      TEST_CHECK(versions.size() == 129 && versions["original"] == 1);
      for (int n = 0; n < 128; ++n) {
        TEST_CHECK(versions["version-" + std::to_string(n)] == 1);
      }
      if (service.historyRetired()) {
        TEST_CHECK(!service.receipt() && service.report().contains(".luciole-create-"));
      } else {
        TEST_CHECK(service.receipt() && read(f.destination("item")) == "original");
      }
    }
    drainHistoryCleanup();
    for (const auto& error : luciole::CopyReceipt::takeCleanupErrors()) {
      TEST_CHECK(error.message.contains("inspection"));
    }
  }
  void testRejectedSnapshotThenRepeatedCopies(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    fs::create_directory(f.destination("item"));
    for (int n = 0; n < 16384; ++n) {
      write(f.destination("item/" + std::to_string(n)), "old");
    }
    std::vector<luciole::Location> sources;
    sources.reserve(128);
    for (int n = 0; n < 128; ++n) {
      fs::create_directory(f.source(std::to_string(n)));
      write(f.source(std::to_string(n) + "/item"), "version-" + std::to_string(n));
      sources.push_back(location(f.source(std::to_string(n) + "/item")));
    }
    pump.run(service, sources, f.destination(""), TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Replace;
    });
    TEST_CHECK(!service.copyReceipt() && read(f.destination("item")) == "version-127");
    TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
      return result.outcome == TransferOutcome::Copied && !result.error;
    }));
    dropTransferHistory(pump, service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    for (const auto& path : fs::recursive_directory_iterator(f.root)) {
      TEST_CHECK(!path.path().filename().native().starts_with(".luciole-create-"));
    }
    f.clean();
  }
} // namespace

int main() {
  return runTransferChecks("Transfer repeated history", [](Pump& pump) {
    testAliasedPreviousTrees(pump);
    testAliasMutationGuards(pump);
    testRepeatedTransferVersions(pump);
    testRepeatedMergeLeaves(pump);
    testIncomingAliasChains(pump);
    testRepeatedHistoryGuards(pump);
    testRepeatedMoveCancellation(pump);
    testRejectedSnapshotThenRepeatedCopies(pump);
  });
}
