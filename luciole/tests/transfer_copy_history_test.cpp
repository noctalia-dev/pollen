#include "fs/cancel_token.h"
#include "fs/posix_fd.h"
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
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using namespace test;

  void testCopyHistory(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Link}) {
      Fixture f;
      luciole::TransferService service;
      const auto raw = std::string("raw-") + static_cast<char>(0xff);
      write(f.source("文.txt"), "original");
      fs::create_directories(f.source("folder/sub"));
      write(f.source("folder/sub/.inside"), "nested");
      fs::create_symlink("missing", f.source("broken"));
      write(f.source(raw), "raw");
      pump.run(
          service,
          {location(f.source("文.txt")), location(f.source("folder")), location(f.source("broken")),
           location(f.source(raw))},
          f.destination(""), action
      );
      TEST_CHECK(service.copyReceipt() && !service.receipt());
      const auto original = fs::status(f.destination("文.txt")).permissions();
      write(f.source("文.txt"), "source changed");
      auto stale = service.copyReceipt();
      std::shared_ptr<const luciole::CopyReceipt> staleHidden;
      for (int cycle = 0; cycle < 3; ++cycle) {
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(service.copyReceipt() && !service.historyRetired() && service.completed() == 4);
        TEST_CHECK(!fs::exists(f.destination("文.txt")) && !fs::exists(f.destination("folder")));
        TEST_CHECK(read(f.source("文.txt")) == "source changed" && read(f.source("folder/sub/.inside")) == "nested");
        luciole::TransferService other;
        pump.replayCopy(other, staleHidden ? staleHidden : stale);
        TEST_CHECK(other.historyRetired() && !other.copyReceipt());
        if (!staleHidden) {
          staleHidden = service.copyReceipt();
        }
        TEST_CHECK(
            service.results()[0].destination
            && fs::is_directory(fs::path(*service.results()[0].destination->nativePath()).parent_path())
        );
        pump.replayCopy(service, service.copyReceipt());
        TEST_CHECK(service.copyReceipt() && !service.historyRetired());
        if (action == TransferAction::Copy) {
          TEST_CHECK(
              read(f.destination("文.txt")) == "original" && read(f.destination("folder/sub/.inside")) == "nested"
          );
          TEST_CHECK(fs::read_symlink(f.destination("broken")) == "missing" && read(f.destination(raw)) == "raw");
        } else {
          TEST_CHECK(fs::read_symlink(f.destination("文.txt")) == f.source("文.txt"));
          TEST_CHECK(fs::read_symlink(f.destination("folder")) == f.source("folder"));
          TEST_CHECK(fs::read_symlink(f.destination("broken")) == f.source("broken"));
        }
        TEST_CHECK(fs::status(f.destination("文.txt")).permissions() == original);
      }
      TEST_CHECK(!service.retryFailed() && !service.replayCopy({}));
      pump.replayCopy(service, service.copyReceipt());
      stale.reset();
      staleHidden.reset();
      pump.cleanup(service);
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
      for (const auto& item : fs::directory_iterator(f.destination(""))) {
        TEST_CHECK(!item.path().filename().native().starts_with(".luciole-create-"));
      }
    }
  }
  void testCopyHistoryGuards(Pump& pump) {
    for (int scenario = 0; scenario < 7; ++scenario) {
      Fixture f;
      luciole::TransferService service;
      write(f.source("a"), "A");
      fs::create_directories(f.source("tree/sub"));
      write(f.source("tree/sub/inside"), "original");
      pump.run(service, {location(f.source("a")), location(f.source("tree"))}, f.destination(""), TransferAction::Copy);
      auto receipt = service.copyReceipt();
      TEST_CHECK(receipt);
      fs::path retained;
      if (scenario >= 5) {
        pump.replayCopy(service, receipt);
        receipt = service.copyReceipt();
        retained = *service.results()[1].destination->nativePath();
        if (scenario == 5) {
          write(retained / "sub/inside", "modified retained data");
        } else {
          fs::create_symlink("missing", f.destination("tree"));
        }
      } else if (scenario <= 1) {
        const auto path = scenario == 0 ? f.destination("a") : f.destination("tree/sub/inside");
        const auto stamp = test::fileStamp(path);
        write(path, scenario == 0 ? "B" : "modified");
        test::restoreTimesAfterEdit(path, stamp);
      } else if (scenario == 2) {
        write(f.destination("tree/sub/new"), "new data");
      } else if (scenario == 3) {
        fs::rename(f.destination("tree"), f.destination("held"));
        fs::create_directory(f.destination("tree"));
      } else {
        fs::rename(f.root / "destination", f.root / "held-parent");
        fs::create_directory(f.root / "destination");
      }
      pump.replayCopy(service, receipt);
      TEST_CHECK(!service.copyReceipt() && service.results().size() == 2);
      TEST_CHECK(service.historyRetired() == (scenario != 6));
      TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
        return result.outcome == TransferOutcome::Failed;
      }));
      if (scenario == 6) {
        TEST_CHECK(!fs::exists(f.destination("a")) && fs::is_symlink(f.destination("tree")));
        TEST_CHECK(fs::remove(f.destination("tree")));
        pump.replayCopy(service, receipt);
        TEST_CHECK(service.copyReceipt() && read(f.destination("a")) == "A");
      } else if (scenario >= 5) {
        TEST_CHECK(!fs::exists(f.destination("a")) && read(retained / "sub/inside") == "modified retained data");
      } else {
        const auto actual = scenario == 4 ? f.root / "held-parent/a" : f.destination("a");
        TEST_CHECK(read(actual) == (scenario == 0 ? "B" : "A"));
      }
      receipt.reset();
      pump.cleanup(service);
      const auto errors = luciole::CopyReceipt::takeCleanupErrors();
      TEST_CHECK(errors.empty() == (scenario != 5));
      if (scenario == 5) {
        TEST_CHECK(
            read(retained / "sub/inside") == "modified retained data"
            && std::ranges::any_of(errors, [&](const auto& error) { return error.message.contains(retained.native()); })
        );
      }
    }
  }
  void testCopyHistoryRetention(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    write(f.source("a.txt"), "incoming");
    write(f.destination("a.txt"), "existing");
    pump.run(
        service, {location(f.source("a.txt")), location(f.source("a.txt"))}, f.destination(""), TransferAction::Copy,
        [](const auto&) { return TransferConflictChoice::KeepBoth; }
    );
    TEST_CHECK(service.copyReceipt() && read(f.destination("a (1).txt")) == "incoming");
    TEST_CHECK(service.results()[1].outcome == TransferOutcome::Skipped);
    pump.replayCopy(service, service.copyReceipt());
    const fs::path retained = *service.results()[0].destination->nativePath();
    TEST_CHECK(read(retained) == "incoming" && read(f.destination("a.txt")) == "existing");
    pump.replayCopy(service, service.copyReceipt());
    TEST_CHECK(read(f.destination("a (1).txt")) == "incoming" && read(f.destination("a.txt")) == "existing");
    pump.replayCopy(service, service.copyReceipt());
    pump.cleanup(service);
    TEST_CHECK(!fs::exists(retained.parent_path()) && read(f.destination("a.txt")) == "existing");
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());

    fs::path deep = f.source("deep");
    for (int i = 0; i < 66; ++i) {
      deep /= "child";
    }
    fs::create_directories(deep);
    pump.run(service, {location(f.source("deep"))}, f.destination(""), TransferAction::Copy);
    TEST_CHECK(service.results()[0].outcome == TransferOutcome::Copied && !service.copyReceipt());
    pump.cleanup(service);
  }
  void testCopyHistoryCancellation(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    std::vector<luciole::Location> sources;
    for (int i = 0; i < 128; ++i) {
      write(f.source(std::to_string(i)), std::to_string(i));
      sources.push_back(location(f.source(std::to_string(i))));
    }
    pump.run(service, sources, f.destination(""), TransferAction::Copy);
    auto receipt = service.copyReceipt();
    TEST_CHECK(receipt);
    luciole::CancelToken token;
    token.cancel();
    std::atomic<std::size_t> completed{0};
    auto result = receipt->reverse(token, completed);
    TEST_CHECK(!result.retireHistory && !result.receipt && completed.load() == 128);
    TEST_CHECK(std::ranges::all_of(result.results, [](const auto& item) {
      return item.outcome == TransferOutcome::Cancelled;
    }));
    token = luciole::CancelToken{};
    completed.store(0);
    std::jthread interrupt([&](const std::stop_token& stop) {
      while (!stop.stop_requested() && completed.load() == 0) {
        std::this_thread::yield();
      }
      token.cancel();
    });
    result = receipt->reverse(token, completed);
    interrupt.request_stop();
    interrupt.join();
    TEST_CHECK(completed.load() == 128);
    for (std::size_t i = 0; i < result.results.size(); ++i) {
      const auto& item = result.results[i];
      if (item.outcome == TransferOutcome::Moved) {
        TEST_CHECK(item.destination && read(*item.destination->nativePath()) == std::to_string(i));
        TEST_CHECK(!fs::exists(f.destination(std::to_string(i))));
      } else {
        TEST_CHECK(
            item.outcome == TransferOutcome::Cancelled && read(f.destination(std::to_string(i))) == std::to_string(i)
        );
      }
      TEST_CHECK(read(f.source(std::to_string(i))) == std::to_string(i));
    }
    result.receipt.reset();
    receipt.reset();
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty() == !result.retireHistory);
  }
  void testRenameRevisions() {
    struct stat before{};
    before.st_dev = 1;
    before.st_ino = 2;
    before.st_mode = S_IFDIR | 0750;
    before.st_nlink = 2;
    before.st_size = 296;
    before.st_mtim = {123, 456};
    before.st_ctim = {123, 789};
    auto after = before;
    after.st_size = 40960;
    TEST_CHECK(luciole::sameFileRevision(before, after));
    TEST_CHECK(luciole::transfer::unchanged(before, after) && luciole::transfer::sameContent(before, after));
    ++after.st_ctim.tv_sec;
    TEST_CHECK(luciole::sameRenamedRevision(before, after));
    ++after.st_mtim.tv_nsec;
    TEST_CHECK(!luciole::sameRenamedRevision(before, after));
    TEST_CHECK(luciole::sameRenamedRevision(before, after, true));
    for (int mutation = 0; mutation < 6; ++mutation) {
      auto changed = after;
      switch (mutation) {
      case 0:
        ++changed.st_ino;
        break;
      case 1:
        ++changed.st_dev;
        break;
      case 2:
        changed.st_mode ^= S_IWUSR;
        break;
      case 3:
        ++changed.st_uid;
        break;
      case 4:
        ++changed.st_gid;
        break;
      case 5:
        ++changed.st_nlink;
        break;
      }
      TEST_CHECK(!luciole::sameRenamedRevision(before, changed, true));
    }
    luciole::HistoryRevisions history;
    history.capture(before);
    history.renamed(before, after, true);
    history.validate(after, after);
    auto changed = after;
    ++changed.st_mtim.tv_nsec;
    bool rejected = false;
    try {
      history.validate(after, changed);
    } catch (const luciole::FileErrorException&) {
      rejected = true;
    }
    TEST_CHECK(rejected);
    for (const auto type : {S_IFREG, S_IFLNK}) {
      before.st_mode = static_cast<mode_t>(type | 0640);
      auto resized = before;
      ++resized.st_size;
      TEST_CHECK(!luciole::sameFileRevision(before, resized));
      TEST_CHECK(!luciole::transfer::unchanged(before, resized) && !luciole::transfer::sameContent(before, resized));
      TEST_CHECK(!luciole::sameRenamedRevision(before, resized, true));
      auto modified = before;
      ++modified.st_mtim.tv_nsec;
      TEST_CHECK(!luciole::sameRenamedRevision(before, modified, true));
    }
  }
  void testReplacementSourceGuard(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Link}) {
      for (bool alias : {false, true}) {
        Fixture f;
        fs::create_directory(f.destination("item"));
        write(f.destination("item/item"), "source bytes");
        write(f.destination("item/keep"), "unrelated bytes");
        if (alias) {
          fs::create_directory_symlink(f.destination("item"), f.root / "alias");
        }
        luciole::TransferService service;
        pump.run(
            service, {location(alias ? f.root / "alias/item" : f.destination("item/item"))}, f.destination(""), action,
            [](const auto&) { return TransferConflictChoice::Replace; }
        );
        TEST_CHECK(service.results()[0].outcome == TransferOutcome::Failed);
        TEST_CHECK(service.results()[0].error->kind == luciole::FileErrorKind::WouldRecurse);
        TEST_CHECK(read(f.destination("item/item")) == "source bytes");
        TEST_CHECK(read(f.destination("item/keep")) == "unrelated bytes");
        f.clean();
      }
    }
  }
  void testReplacementTimestampGuards(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Move}) {
      for (const bool changeRetained : {false, true}) {
        Fixture f;
        fs::create_directories(f.source("item/sub"));
        fs::create_directories(f.destination("item/sub"));
        write(f.source("item/sub/file"), "incoming");
        write(f.destination("item/sub/file"), "previous");
        const auto old = luciole::transfer::info(AT_FDCWD, f.destination("item").native());
        luciole::TransferService service;
        pump.run(service, {location(f.source("item"))}, f.destination(""), action, [](const auto&) {
          return TransferConflictChoice::Replace;
        });
        TEST_CHECK(service.copyReceipt() || service.receipt());
        const auto retained = retainedItem(f, old);
        const auto changed = changeRetained ? retained : f.destination("item");
        struct stat current{};
        TEST_CHECK(::lstat(changed.c_str(), &current) == 0);
        const timespec times[]{{0, UTIME_OMIT}, {current.st_mtim.tv_sec - 10, current.st_mtim.tv_nsec}};
        TEST_CHECK(::utimensat(AT_FDCWD, changed.c_str(), times, AT_SYMLINK_NOFOLLOW) == 0);
        if (action == TransferAction::Copy) {
          pump.replayCopy(service, service.copyReceipt());
        } else {
          pump.replay(service, service.receipt());
        }
        TEST_CHECK(service.historyRetired() && !service.copyReceipt() && !service.receipt());
        TEST_CHECK(service.results()[0].outcome == TransferOutcome::Failed);
        TEST_CHECK(read(f.destination("item/sub/file")) == "incoming");
        TEST_CHECK(read(retained / "sub/file") == "previous");
        service.takeCopyReceipt().reset();
        service.takeReceipt().reset();
        pump.until([] { return !luciole::CopyReceipt::cleanupPending() && !luciole::MoveReceipt::cleanupPending(); });
        (void)luciole::CopyReceipt::takeCleanupErrors();
        if (changeRetained) {
          TEST_CHECK(read(retained / "sub/file") == "previous");
        }
      }
    }
  }
  void testReplacementHistory(Pump& pump) {
    for (const auto action : {TransferAction::Copy, TransferAction::Link}) {
      for (const bool finishUndone : {false, true}) {
        for (int variant = 0; variant < 5; ++variant) {
          Fixture f;
          luciole::TransferService service;
          const std::string name = "item 文";
          const bool incomingFolder = variant == 1 || variant == 3;
          const bool previousFolder = variant == 1 || variant == 2;
          write(f.root / "protected", "outside data");
          if (incomingFolder) {
            fs::create_directories(f.source(name) / "sub");
            write(f.source(name) / "sub/.new", "incoming");
          } else if (variant == 4) {
            fs::create_symlink("incoming-missing", f.source(name));
          } else {
            write(f.source(name), "incoming");
          }
          if (previousFolder) {
            fs::create_directories(f.destination(name) / "sub");
            write(f.destination(name) / "sub/old", "previous");
            fs::create_symlink(f.root / "protected", f.destination(name) / "sub/link");
            TEST_CHECK(::chmod(f.destination(name).c_str(), 0750) == 0);
          } else if (variant == 4) {
            fs::create_symlink("previous-missing", f.destination(name));
          } else {
            write(f.destination(name), "previous");
            TEST_CHECK(::chmod(f.destination(name).c_str(), 0640) == 0);
          }
          struct stat old{};
          TEST_CHECK(::lstat(f.destination(name).c_str(), &old) == 0);
          pump.run(service, {location(f.source(name))}, f.destination(""), action, [](const auto&) {
            return TransferConflictChoice::Replace;
          });
          TEST_CHECK(service.copyReceipt() && !service.results()[0].error);
          if (action == TransferAction::Copy && variant == 0) {
            TEST_CHECK(fs::remove(f.source(name)));
          }
          const auto verifyIncoming = [&] {
            if (action == TransferAction::Link) {
              TEST_CHECK(fs::read_symlink(f.destination(name)) == f.source(name));
            } else if (incomingFolder) {
              TEST_CHECK(read(f.destination(name) / "sub/.new") == "incoming");
            } else if (variant == 4) {
              TEST_CHECK(fs::read_symlink(f.destination(name)) == "incoming-missing");
            } else {
              TEST_CHECK(read(f.destination(name)) == "incoming");
            }
          };
          const auto verifyPrevious = [&] {
            struct stat restored{};
            TEST_CHECK(::lstat(f.destination(name).c_str(), &restored) == 0);
            TEST_CHECK(
                restored.st_ino == old.st_ino && restored.st_dev == old.st_dev && restored.st_mode == old.st_mode
            );
            // XFS updates a directory's mtime during an exchange. File mtimes must remain exact.
            if (!previousFolder) {
              TEST_CHECK(
                  restored.st_mtim.tv_sec == old.st_mtim.tv_sec && restored.st_mtim.tv_nsec == old.st_mtim.tv_nsec
              );
            }
            if (previousFolder) {
              TEST_CHECK(read(f.destination(name) / "sub/old") == "previous");
            } else if (variant == 4) {
              TEST_CHECK(fs::read_symlink(f.destination(name)) == "previous-missing");
            } else {
              TEST_CHECK(read(f.destination(name)) == "previous");
            }
          };
          for (int cycle = 0; cycle < 3; ++cycle) {
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(service.copyReceipt() && !service.historyRetired());
            verifyPrevious();
            TEST_CHECK(service.results()[0].children.size() == 2);
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(service.copyReceipt() && !service.historyRetired());
            verifyIncoming();
          }
          if (finishUndone) {
            pump.replayCopy(service, service.copyReceipt());
            TEST_CHECK(service.copyReceipt() && !service.historyRetired());
            verifyPrevious();
          }
          pump.cleanup(service);
          TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
          if (finishUndone) {
            verifyPrevious();
          } else {
            verifyIncoming();
          }
          TEST_CHECK(read(f.root / "protected") == "outside data");
          for (const auto& item : fs::directory_iterator(f.destination(""))) {
            TEST_CHECK(!item.path().filename().native().starts_with(".luciole-create-"));
          }
          f.clean();
        }
      }
    }
  }
  void testCopyMergeHistory(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    fs::create_directories(f.source("tree/sub/fresh"));
    fs::create_directories(f.destination("tree/sub"));
    write(f.source("tree/sub/file"), "incoming");
    write(f.source("tree/sub/fresh/data"), "fresh");
    write(f.source("tree/top"), "top");
    write(f.destination("tree/sub/file"), "previous");
    write(f.destination("tree/keep"), "keep");
    TEST_CHECK(::chmod(f.destination("tree").c_str(), 0750) == 0);
    struct stat parent{};
    TEST_CHECK(::stat(f.destination("tree").c_str(), &parent) == 0);
    pump.run(service, {location(f.source("tree"))}, f.destination(""), TransferAction::Copy, [](const auto& conflict) {
      return conflict.canMerge ? TransferConflictChoice::Merge : TransferConflictChoice::Replace;
    });
    TEST_CHECK(service.copyReceipt() && !service.results()[0].error);
    write(f.destination("tree/keep"), "edited destination-only data");
    write(f.destination("tree/sub/added"), "user data");
    for (int cycle = 0; cycle < 3; ++cycle) {
      pump.replayCopy(service, service.copyReceipt());
      TEST_CHECK(service.copyReceipt() && read(f.destination("tree/sub/file")) == "previous");
      TEST_CHECK(!fs::exists(f.destination("tree/sub/fresh")) && !fs::exists(f.destination("tree/top")));
      TEST_CHECK(
          read(f.destination("tree/keep")) == "edited destination-only data"
          && read(f.destination("tree/sub/added")) == "user data"
      );
      pump.replayCopy(service, service.copyReceipt());
      TEST_CHECK(service.copyReceipt() && read(f.destination("tree/sub/file")) == "incoming");
      TEST_CHECK(read(f.destination("tree/sub/fresh/data")) == "fresh" && read(f.destination("tree/top")) == "top");
      struct stat current{};
      TEST_CHECK(
          ::stat(f.destination("tree").c_str(), &current) == 0
          && current.st_ino == parent.st_ino
          && current.st_mode == parent.st_mode
      );
    }
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    TEST_CHECK(read(f.source("tree/sub/file")) == "incoming");
    f.clean();

    fs::create_directory(f.source("empty"));
    fs::create_directory(f.destination("empty"));
    write(f.destination("empty/keep"), "kept");
    pump.run(service, {location(f.source("empty"))}, f.destination(""), TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Merge;
    });
    TEST_CHECK(!service.copyReceipt() && read(f.destination("empty/keep")) == "kept");
    write(f.source("new"), "new");
    pump.run(
        service, {location(f.source("empty")), location(f.source("new"))}, f.destination(""), TransferAction::Copy,
        [](const auto&) { return TransferConflictChoice::Merge; }
    );
    TEST_CHECK(service.copyReceipt());
    pump.replayCopy(service, service.copyReceipt());
    TEST_CHECK(!fs::exists(f.destination("new")) && read(f.destination("empty/keep")) == "kept");
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
  }
  void testReplacementGuards(Pump& pump) {
    for (int scenario = 0; scenario < 6; ++scenario) {
      Fixture f;
      luciole::TransferService service;
      write(f.source("a"), "new-a");
      fs::create_directories(f.source("b/sub"));
      write(f.source("b/sub/value"), "new-b");
      write(f.destination("a"), "old-a");
      fs::create_directories(f.destination("b/sub"));
      write(f.destination("b/sub/value"), "old-b");
      struct stat oldB{};
      TEST_CHECK(::lstat(f.destination("b").c_str(), &oldB) == 0);
      pump.run(
          service, {location(f.source("a")), location(f.source("b"))}, f.destination(""), TransferAction::Copy,
          [](const auto&) { return TransferConflictChoice::Replace; }
      );
      auto receipt = service.copyReceipt();
      TEST_CHECK(receipt);
      const auto retained = retainedItem(f, oldB);
      if (scenario == 0) {
        write(f.destination("b/sub/value"), "edited-new");
      } else if (scenario == 1) {
        write(retained / "sub/value", "edited-old");
      } else if (scenario == 2) {
        fs::rename(f.destination("b"), f.root / "held-b");
        fs::create_directory(f.destination("b"));
      } else if (scenario == 3) {
        fs::rename(f.destination(""), f.root / "held-parent");
        fs::create_directory(f.destination(""));
      } else if (scenario == 4) {
        pump.replayCopy(service, receipt);
        receipt = service.copyReceipt();
        write(f.destination("b/sub/value"), "edited-restored-old");
      } else {
        fs::rename(retained.parent_path(), f.destination("changed-stage"));
      }
      pump.replayCopy(service, receipt);
      TEST_CHECK(!service.copyReceipt() && service.historyRetired());
      TEST_CHECK(std::ranges::all_of(service.results(), [](const auto& result) {
        return result.outcome == TransferOutcome::Failed;
      }));
      TEST_CHECK(
          read((scenario == 3 ? f.root / "held-parent/a" : f.destination("a"))) == (scenario == 4 ? "old-a" : "new-a")
      );
      TEST_CHECK(read(f.source("a")) == "new-a" && read(f.source("b/sub/value")) == "new-b");
      receipt.reset();
      pump.cleanup(service);
      TEST_CHECK(!luciole::CopyReceipt::takeCleanupErrors().empty());
      if (scenario == 1) {
        TEST_CHECK(read(retained / "sub/value") == "edited-old");
      }
      if (scenario == 4) {
        TEST_CHECK(read(f.destination("b/sub/value")) == "edited-restored-old");
      }
    }
  }
  void testReplacementAlias(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    write(f.source("item"), "new");
    write(f.destination("item"), "old");
    fs::create_hard_link(f.destination("item"), f.root / "alias");
    pump.run(service, {location(f.source("item"))}, f.destination(""), TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Replace;
    });
    TEST_CHECK(service.copyReceipt() && service.results()[0].outcome == TransferOutcome::Copied);
    TEST_CHECK(read(f.destination("item")) == "new" && read(f.root / "alias") == "old");
    pump.replayCopy(service, service.copyReceipt());
    TEST_CHECK(service.copyReceipt() && fs::equivalent(f.destination("item"), f.root / "alias"));
    pump.replayCopy(service, service.copyReceipt());
    TEST_CHECK(service.copyReceipt() && read(f.destination("item")) == "new");
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty() && read(f.root / "alias") == "old");
  }
  void testIncompleteReplacement(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    write(f.source("item"), "new");
    write(f.destination("item"), "old");
    struct stat old{};
    TEST_CHECK(::stat(f.destination("item").c_str(), &old) == 0);
    pump.run(
        service, {location(f.source("item")), location(f.source("missing"))}, f.destination(""), TransferAction::Copy,
        [](const auto&) { return TransferConflictChoice::Replace; }
    );
    TEST_CHECK(!service.copyReceipt() && service.results()[0].outcome == TransferOutcome::Copied);
    TEST_CHECK(service.results()[1].outcome == TransferOutcome::Failed);
    const auto retained = retainedItem(f, old);
    TEST_CHECK(service.report().contains(location(retained).uri()));
    pump.cleanup(service);
    TEST_CHECK(!luciole::CopyReceipt::takeCleanupErrors().empty());
    TEST_CHECK(read(retained) == "old" && read(f.destination("item")) == "new");
  }
  void testReplacementCancellation(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    constexpr std::size_t count = 128;
    std::vector<luciole::Location> sources;
    for (std::size_t i = 0; i < count; ++i) {
      const auto name = std::to_string(i);
      write(f.source(name), "new-" + name);
      write(f.destination(name), "old-" + name);
      sources.push_back(location(f.source(name)));
    }
    pump.run(service, sources, f.destination(""), TransferAction::Copy, [](const auto&) {
      return TransferConflictChoice::Replace;
    });
    auto receipt = service.copyReceipt();
    TEST_CHECK(receipt);
    luciole::CancelToken token;
    token.cancel();
    std::atomic<std::size_t> completed{0};
    auto result = receipt->reverse(token, completed);
    TEST_CHECK(!result.retireHistory && completed.load() == count);
    TEST_CHECK(std::ranges::all_of(result.results, [](const auto& item) {
      return item.outcome == TransferOutcome::Cancelled;
    }));
    token = luciole::CancelToken{};
    completed.store(0);
    std::jthread interrupt([&](const std::stop_token& stop) {
      while (!stop.stop_requested() && completed.load() == 0) {
        std::this_thread::yield();
      }
      token.cancel();
    });
    result = receipt->reverse(token, completed);
    interrupt.request_stop();
    interrupt.join();
    TEST_CHECK(completed.load() == count);
    for (std::size_t i = 0; i < count; ++i) {
      const auto& item = result.results[i];
      const auto name = std::to_string(i);
      const bool moved = item.outcome == TransferOutcome::Moved;
      TEST_CHECK(moved || item.outcome == TransferOutcome::Cancelled);
      TEST_CHECK(read(f.destination(name)) == (moved ? "old-" : "new-") + name);
      if (moved) {
        TEST_CHECK(item.children.size() == 2 && item.children[0].destination);
        TEST_CHECK(read(*item.children[0].destination->nativePath()) == "new-" + name);
      } else {
        TEST_CHECK(item.destination && read(*item.destination->nativePath()) == "old-" + name);
      }
      TEST_CHECK(read(f.source(name)) == "new-" + name);
    }
    result.receipt.reset();
    receipt.reset();
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty() == !result.retireHistory);
  }
  void testFailedRetentionHandoff() {
    Fixture f;
    write(f.source("item"), "incoming");
    fs::create_directories(f.destination("item/sub"));
    write(f.destination("item/sub/old"), "previous");
    write(f.destination("item/sub/keep"), "unrelated old data");
    auto sourceParent = luciole::checkedFd(::open(f.source("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto targetParent = luciole::checkedFd(::open(f.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    const auto source = location(f.source("item"));
    auto target = std::make_shared<const luciole::transfer::Destination>(
        luciole::transfer::Destination{location(f.destination("")), luciole::statFd(targetParent.get()), {}}
    );
    luciole::transfer::Node node(
        {0,
         source,
         {},
         "item",
         luciole::transfer::info(sourceParent.get(), "item"),
         f.source("").native(),
         luciole::statFd(sourceParent.get())},
        target, luciole::TransferResult(source)
    );
    std::atomic<std::uint64_t> bytes{0};
    luciole::transfer::Work work({}, bytes, [](const auto&, const auto&, const auto&, const auto&, bool) {
      return TransferConflictChoice::Replace;
    });
    std::size_t remaining = 16384;
    work.prepareCopy = [&](const auto&, const auto& destination, int parent, int stage, bool replacing) {
      auto proof = luciole::CopyEffect::prepare(destination, parent, stage, replacing, remaining, {});
      // An external writer changes a nested previous item after capture; its directory stamp is unchanged.
      write(f.destination("item/sub/old"), "edited previous data");
      return proof;
    };
    work.recordCopy = [](const auto& proof, int from) { (void)proof->published(from); };
    luciole::transfer::execute(node, TransferAction::Copy, work, false);
    TEST_CHECK(node.result.outcome == TransferOutcome::Partial && !node.result.retryable && node.result.error);
    TEST_CHECK(read(f.destination("item")) == "incoming" && read(f.source("item")) == "incoming");
    bool found = false;
    for (const auto& item : fs::directory_iterator(f.destination(""))) {
      if (item.path().filename().native().starts_with(".luciole-transfer-")) {
        TEST_CHECK(read(item.path() / "item/sub/old") == "edited previous data");
        TEST_CHECK(read(item.path() / "item/sub/keep") == "unrelated old data");
        TEST_CHECK(node.result.error->message.contains(item.path().filename().native()));
        found = true;
      }
    }
    TEST_CHECK(found);
  }
  void testAliasRemovalDuringPublication() {
    Fixture f;
    write(f.source("item"), "incoming");
    write(f.destination("item"), "previous");
    fs::create_hard_link(f.destination("item"), f.root / "alias");
    auto from = luciole::checkedFd(::open(f.source("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto to = luciole::checkedFd(::open(f.destination("").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    luciole::transfer::Source captured{
        0,
        location(f.source("item")),
        {},
        "item",
        luciole::transfer::info(from.get(), "item"),
        f.source("").native(),
        luciole::statFd(from.get())
    };
    auto destination = std::make_shared<const luciole::transfer::Destination>(
        luciole::transfer::Destination{location(f.destination("")), luciole::statFd(to.get()), {}}
    );
    luciole::transfer::Node node(std::move(captured), destination, luciole::TransferResult(location(f.source("item"))));
    std::atomic<std::uint64_t> bytes{0};
    luciole::transfer::Work work({}, bytes, [](const auto&, const auto&, const auto&, const auto&, bool) {
      return TransferConflictChoice::Replace;
    });
    work.history = std::make_shared<luciole::HistoryRevisions>();
    work.prepareCopy = [&](const auto&, const auto& target, int parent, int stage, bool replacing) {
      std::size_t remaining = 32;
      auto proof = luciole::CopyEffect::prepare(target, parent, stage, replacing, remaining, {}, work.history);
      // The rename must not adopt an external unlink as its own cleanup.
      TEST_CHECK(fs::remove(f.root / "alias"));
      return proof;
    };
    bool recorded = false;
    work.recordCopy = [&](const auto&, int) { recorded = true; };
    luciole::transfer::execute(node, TransferAction::Copy, work, false);
    TEST_CHECK(node.result.outcome == TransferOutcome::Partial && node.result.error && !recorded);
    TEST_CHECK(read(f.source("item")) == "incoming" && read(f.destination("item")) == "incoming");
    bool retained = false;
    for (const auto& entry : fs::directory_iterator(f.destination(""))) {
      if (entry.path().filename().native().starts_with(".luciole-transfer-")) {
        TEST_CHECK(read(entry.path() / "item") == "previous");
        TEST_CHECK(node.result.error->message.contains(entry.path().filename().native()));
        retained = true;
      }
    }
    TEST_CHECK(retained);
  }
  void testRepeatedDestinationRecovery(Pump& pump) {
    Fixture f;
    luciole::TransferService service;
    fs::create_directories(f.source("one"));
    fs::create_directories(f.source("two"));
    write(f.source("one/item"), "first");
    write(f.source("two/item"), "second");
    write(f.destination("item"), "original");
    pump.run(
        service, {location(f.source("one/item")), location(f.source("two/item"))}, f.destination(""),
        TransferAction::Copy, [](const auto&) { return TransferConflictChoice::Replace; }
    );
    TEST_CHECK(service.copyReceipt() && service.copyReceipt()->size() == 1 && read(f.destination("item")) == "second");
    for (int cycle = 0; cycle < 3; ++cycle) {
      pump.replayCopy(service, service.copyReceipt());
      TEST_CHECK(service.copyReceipt() && read(f.destination("item")) == "original");
      pump.replayCopy(service, service.copyReceipt());
      TEST_CHECK(service.copyReceipt() && read(f.destination("item")) == "second");
    }
    pump.cleanup(service);
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    TEST_CHECK(read(f.source("one/item")) == "first" && read(f.source("two/item")) == "second");
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string_view(argv[1]) == "--replacement-filesystem") {
    fixtureParent = argv[2];
    TEST_CHECK(fs::is_directory(fixtureParent));
    return runTransferChecks("Transfer copy history on " + fixtureParent, [](Pump& pump) {
      testRenameRevisions();
      testReplacementHistory(pump);
      testReplacementGuards(pump);
      testFailedRetentionHandoff();
      testReplacementSourceGuard(pump);
      testReplacementTimestampGuards(pump);
    });
  }
  TEST_CHECK(argc == 1);
  return runTransferChecks("Transfer copy history", [](Pump& pump) {
    testRenameRevisions();
    testReplacementSourceGuard(pump);
    testReplacementTimestampGuards(pump);
    testCopyHistory(pump);
    testCopyHistoryGuards(pump);
    testCopyHistoryRetention(pump);
    testCopyHistoryCancellation(pump);
    testReplacementHistory(pump);
    testCopyMergeHistory(pump);
    testReplacementGuards(pump);
    testReplacementAlias(pump);
    testIncompleteReplacement(pump);
    testReplacementCancellation(pump);
    testFailedRetentionHandoff();
    testAliasRemovalDuringPublication();
    testRepeatedDestinationRecovery(pump);
  });
}
