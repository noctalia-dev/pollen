#pragma once

#include "core/glib_poll_source.h"
#include "fs/posix_fd.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/move_receipt.h"
#include "operations/transfer/transfer_service.h"
#include "operations/transfer/transfer_staging.h"
#include "tests/test_check.h"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <poll.h>
#include <print>
#include <sched.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace test {
  namespace fs = std::filesystem;
  using luciole::TransferAction;
  using luciole::TransferConflictChoice;
  using luciole::TransferOutcome;
  // Where fixtures are created; the manual filesystem checks point it elsewhere.
  inline std::string fixtureParent = "/tmp";
  inline void write(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }
  inline std::string read(const fs::path& path) {
    std::ifstream input(path);
    return {(std::istreambuf_iterator<char>(input)), {}};
  }
  inline luciole::Location location(const fs::path& path) { return luciole::Location::fromPath(path.native()); }
  inline void drainHistoryCleanup() {
    GlibPollSource source;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (luciole::CopyReceipt::cleanupPending() || luciole::transfer::cleanupPending()) {
      TEST_CHECK(std::chrono::steady_clock::now() < deadline);
      std::vector<pollfd> fds;
      const auto first = source.addPollFds(fds);
      TEST_CHECK(::poll(fds.data(), fds.size(), 1) >= 0);
      source.dispatch(fds, first);
    }
  }
  struct Fixture {
    fs::path root;
    explicit Fixture(const std::string& parent = fixtureParent) {
      std::string name = parent + "/luciole-transfer-XXXXXX";
      TEST_CHECK(::mkdtemp(name.data()) != nullptr);
      root = name;
      fs::create_directory(root / "source");
      fs::create_directory(root / "destination");
    }
    ~Fixture() {
      drainHistoryCleanup();
      std::error_code error;
      for (const auto& item :
           fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, error)) {
        if (item.is_directory() && !item.is_symlink()) {
          fs::permissions(item.path(), fs::perms::owner_all, fs::perm_options::add, error);
        }
      }
      fs::remove_all(root, error);
    }
    fs::path source(const std::string& name) const { return root / "source" / name; }
    fs::path destination(const std::string& name) const { return root / "destination" / name; }
    void clean() const {
      drainHistoryCleanup();
      for (const auto& item : fs::recursive_directory_iterator(root)) {
        TEST_CHECK(!item.path().filename().native().starts_with(".luciole-transfer-"));
      }
    }
  };
  class Pump {
  public:
    void until(const std::function<bool()>& done) {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      while (!done()) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        std::vector<pollfd> fds;
        const auto first = m_source.addPollFds(fds);
        TEST_CHECK(::poll(fds.data(), fds.size(), 1) >= 0);
        m_source.dispatch(fds, first);
      }
    }
    // Drives the loop for a fixed span, used to observe a parked worker.
    void pumpFor(std::chrono::milliseconds span) {
      const auto end = std::chrono::steady_clock::now() + span;
      while (std::chrono::steady_clock::now() < end) {
        std::vector<pollfd> fds;
        const auto first = m_source.addPollFds(fds);
        TEST_CHECK(::poll(fds.data(), fds.size(), 1) >= 0);
        m_source.dispatch(fds, first);
      }
    }
    void
    run(luciole::TransferService& service, std::vector<luciole::Location> sources, const fs::path& destination,
        TransferAction action, std::function<TransferConflictChoice(const luciole::TransferConflict&)> choose = {}) {
      TEST_CHECK(service.start({std::move(sources), location(destination), action}));
      std::uint64_t handled = 0;
      until([&] {
        if (const auto conflict = service.conflict(); conflict && conflict->id != handled) {
          handled = conflict->id;
          TEST_CHECK(!service.resolve(conflict->id + 100000, TransferConflictChoice::Replace));
          const auto decision = choose ? choose(*conflict) : TransferConflictChoice::Cancel;
          TEST_CHECK(service.resolve(conflict->id, decision));
        }
        return !service.busy();
      });
    }
    void replay(luciole::TransferService& service, const std::shared_ptr<const luciole::MoveReceipt>& receipt) {
      TEST_CHECK(receipt && service.replay(receipt));
      until([&] { return !service.busy(); });
    }
    void replayCopy(luciole::TransferService& service, const std::shared_ptr<const luciole::CopyReceipt>& receipt) {
      TEST_CHECK(receipt && service.replayCopy(receipt));
      until([&] { return !service.busy(); });
    }
    void cleanup(luciole::TransferService& service) {
      service.takeCopyReceipt().reset();
      until([] { return !luciole::CopyReceipt::cleanupPending(); });
    }

  private:
    GlibPollSource m_source;
  };
  inline fs::path retainedItem(const Fixture& fixture, const struct stat& expected) {
    for (const auto& item : fs::recursive_directory_iterator(fixture.destination(""))) {
      if (item.path().filename().native().starts_with(".luciole-create-")) {
        struct stat current{};
        const auto path = item.path() / "item";
        if (::lstat(path.c_str(), &current) == 0
            && current.st_dev == expected.st_dev
            && current.st_ino == expected.st_ino) {
          return path;
        }
      }
    }
    throw std::runtime_error("Retained destination not found");
  }
  inline bool hasTransferHistory(const luciole::TransferService& service, TransferAction action) {
    return action == TransferAction::Move ? service.receipt() != nullptr : service.copyReceipt() != nullptr;
  }
  inline void reverseTransfer(Pump& pump, luciole::TransferService& service, TransferAction action) {
    if (action == TransferAction::Move) {
      pump.replay(service, service.receipt());
    } else {
      pump.replayCopy(service, service.copyReceipt());
    }
    if (!hasTransferHistory(service, action)) {
      std::println(stderr, "{}", service.report());
    }
  }
  inline void dropTransferHistory(Pump& pump, luciole::TransferService& service) {
    service.takeReceipt().reset();
    service.takeCopyReceipt().reset();
    pump.until([] { return !luciole::CopyReceipt::cleanupPending(); });
  }
  inline std::vector<luciole::Location> overlappingCopies(Fixture& f) {
    fs::create_directories(f.source("one/tree/sub/empty"));
    fs::create_directories(f.source("one/tree/sub/becomes-file"));
    fs::create_directories(f.source("two/tree/sub/becomes-folder"));
    fs::create_directories(f.source("two/tree/sub/fresh"));
    fs::create_directories(f.source("three/tree/sub/fresh"));
    TEST_CHECK(::chmod(f.source("one/tree/sub").c_str(), 0755) == 0);
    write(f.source("one/tree/sub/item"), "first");
    write(f.source("one/tree/sub/keep"), "untouched");
    write(f.source("one/tree/sub/.hidden"), "hidden");
    write(f.source("one/tree/sub/becomes-folder"), "old file");
    write(f.source("one/tree/sub/becomes-file/old"), "old folder");
    fs::create_symlink("missing-first", f.source("one/tree/sub/link"));
    write(f.source("two/tree/sub/item"), "second");
    write(f.source("two/tree/sub/becomes-folder/new"), "new folder");
    write(f.source("two/tree/sub/becomes-file"), "new file");
    write(f.source("two/tree/sub/fresh/data"), "fresh data");
    fs::create_symlink("missing-second", f.source("two/tree/sub/link"));
    write(f.source("three/tree/sub/item"), "third");
    write(f.source("three/tree/sub/fresh/added"), "added data");
    write(f.source("three/tree/sub/" + std::string("raw-") + static_cast<char>(0xff)), "raw name");
    return {location(f.source("one/tree")), location(f.source("two/tree")), location(f.source("three/tree"))};
  }
  inline std::string patternedBytes(std::size_t size) {
    std::string data(size, '\0');
    for (std::size_t i = 0; i < size; ++i) {
      data[i] = static_cast<char>((i * 131U + (i >> 8U) * 17U + 7U) & 0xffU);
    }
    return data;
  }
  inline void noPrivateMoves(const Fixture& fixture) {
    drainHistoryCleanup();
    TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
    for (const auto& item : fs::recursive_directory_iterator(fixture.root)) {
      TEST_CHECK(!item.path().filename().native().starts_with(".luciole-"));
    }
  }
  inline bool differentDevices(const Fixture& source, const Fixture& target) {
    struct stat from{}, to{};
    TEST_CHECK(::stat(source.root.c_str(), &from) == 0 && ::stat(target.root.c_str(), &to) == 0);
    return from.st_dev != to.st_dev;
  }
  inline void finish(
      Pump& pump, luciole::TransferService& service,
      const std::function<TransferConflictChoice(const luciole::TransferConflict&)>& choose, bool all = false
  ) {
    std::uint64_t handled = 0;
    pump.until([&] {
      if (const auto conflict = service.conflict(); conflict && conflict->id != handled) {
        handled = conflict->id;
        TEST_CHECK(service.resolve(conflict->id, choose(*conflict), all));
      }
      return !service.busy();
    });
  }

  // Runs `checks`, then waits for the deferred cleanup of history and fails if that left anything behind.
  inline int runTransferChecks(std::string_view name, const std::function<void(Pump&)>& checks) {
    try {
      luciole::raiseFileDescriptorLimit();
      Pump pump;
      checks(pump);
      pump.until([] { return !luciole::CopyReceipt::cleanupPending() && !luciole::transfer::cleanupPending(); });
      TEST_CHECK(luciole::CopyReceipt::takeCleanupErrors().empty());
      TEST_CHECK(luciole::transfer::takeCleanupErrors().empty());
      std::println("{} checks passed", name);
      return 0;
    } catch (const std::exception& error) {
      std::println(stderr, "{}: {}", name, error.what());
      return 1;
    }
  }

  inline std::size_t threadCount() {
    std::error_code error;
    std::size_t count = 0;
    for (const auto& entry : fs::directory_iterator("/proc/self/task", error)) {
      (void)entry;
      ++count;
    }
    return count;
  }

  // Moves the process into a private mount namespace for bind-mount checks, re-executing it when GLib already has
  // threads: `inMountNamespace` for that second run. Returns the exit code when this process has nothing left to do.
  inline std::optional<int> enterMountNamespace(bool inMountNamespace, char** argv) {
    if (!inMountNamespace) {
      if (threadCount() > 1) {
        // GLib/GVfs threads created before main() stay in the old mount namespace after unshare(CLONE_NEWNS).
        // Isolate a single-threaded forked child into a private mount namespace before re-executing.
        char* childArgv[] = {argv[0], argv[1], const_cast<char*>("--in-mount-ns"), nullptr};
        const pid_t pid = ::fork();
        TEST_CHECK(pid >= 0);
        if (pid == 0) {
          if (::unshare(CLONE_NEWNS) != 0) {
            _exit(errno == EPERM || errno == EACCES || errno == EINVAL ? 77 : 1);
          }
          if (::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
            _exit(1);
          }
          ::execv("/proc/self/exe", childArgv);
          _exit(127);
        }
        int status = 0;
        TEST_CHECK(::waitpid(pid, &status, 0) == pid);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 77) {
          std::println("Bind-mount history checks unavailable: cannot create a private mount namespace");
          return 77;
        }
        return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
      }
      // Always create a private mount namespace before changing propagation or making any bind mount.
      if (::unshare(CLONE_NEWNS) != 0) {
        std::println(
            "Bind-mount history checks unavailable: cannot create a private mount namespace ({})",
            luciole::errnoError(errno).message
        );
        return 77;
      }
      TEST_CHECK(::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) == 0);
    }
    return std::nullopt;
  }
} // namespace test
