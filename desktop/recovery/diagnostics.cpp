#include "recovery/diagnostics.h"

#include "app/build_info.h"
#include "core/log.h"

#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <glib/gstdio.h>
#include <link.h>
#include <new>
#include <span>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pollen::desktop::recovery {
  namespace {
    constexpr Logger kLog("recovery");
    constexpr std::array<char, 4> kSignature{'P', 'D', 'R', '1'};

    std::string snapshotPath(std::string_view run) {
      const auto* dir = std::getenv("XDG_RUNTIME_DIR");
      if (!dir || *dir != '/' || run.empty() || run.find_first_not_of("0123456789-") != std::string_view::npos) {
        return {};
      }
      return std::format("{}/pollen-desktop-{}.run", dir, run);
    }

    std::string_view describe(Activity activity) {
      switch (activity) {
      case Activity::Unknown:
        return {};
      case Activity::Startup:
        return "Starting Desktop";
      case Activity::Deferred:
        return "Running deferred callbacks";
      case Activity::WaylandDispatch:
        return "Dispatching Wayland events";
      case Activity::WaylandFlush:
        return "Sending Wayland requests";
      case Activity::PreparePoll:
        return "Preparing event sources";
      case Activity::Poll:
        return "Waiting for events";
      case Activity::WaylandRead:
        return "Reading Wayland events";
      case Activity::DispatchSource:
        return "Dispatching an event source";
      case Activity::FrameWork:
        return "Preparing frames";
      case Activity::Render:
        return "Rendering surfaces";
      case Activity::Shutdown:
        return "Shutting down";
      }
      return {};
    }

    // Read the running executable's GNU note. The installed binary may have
    // been replaced by the time the session records a failure.
    struct Build {
      std::array<char, 96> version{};
      std::array<unsigned char, 64> id{};
      std::uint32_t size = 0;
    };

    int findBuild(dl_phdr_info* info, std::size_t, void* data) {
      if (reinterpret_cast<std::uintptr_t>(info->dlpi_phdr) != getauxval(AT_PHDR)) {
        return 0;
      }
      for (const auto& segment : std::span(info->dlpi_phdr, info->dlpi_phnum)) {
        if (segment.p_type != PT_NOTE || segment.p_align > 4) {
          continue;
        }
        std::span notes(reinterpret_cast<const unsigned char*>(info->dlpi_addr + segment.p_vaddr), segment.p_memsz);
        while (notes.size() >= sizeof(ElfW(Nhdr))) {
          ElfW(Nhdr) note{};
          std::memcpy(&note, notes.data(), sizeof(note));
          notes = notes.subspan(sizeof(note));
          const auto aligned = [](std::uint32_t bytes) {
            return (static_cast<std::uint64_t>(bytes) + 3) & ~std::uint64_t{3};
          };
          const auto name = aligned(note.n_namesz);
          const auto desc = aligned(note.n_descsz);
          if (name > notes.size() || desc > notes.size() - name) {
            break;
          }
          auto& build = *static_cast<Build*>(data);
          if (note.n_type == NT_GNU_BUILD_ID
              && note.n_namesz == 4
              && std::memcmp(notes.data(), "GNU", 4) == 0
              && note.n_descsz <= build.id.size()) {
            build.size = note.n_descsz;
            std::memcpy(build.id.data(), notes.data() + static_cast<std::size_t>(name), build.size);
            return 1;
          }
          notes = notes.subspan(static_cast<std::size_t>(name + desc));
        }
      }
      return 1;
    }
  } // namespace

  struct RunSnapshot {
    struct Steps {
      Activity current = Activity::Startup;
      Activity previous = Activity::Unknown;
    };
    static_assert(sizeof(Steps) == sizeof(std::uint16_t));
    std::array<char, 4> signature = kSignature;
    alignas(std::atomic_ref<std::uint16_t>::required_alignment) std::uint16_t steps =
        std::bit_cast<std::uint16_t>(Steps{});
    std::uint8_t skipPlugins = 0;
    std::uint32_t unresponsiveSeconds = 0;
    Build build;
  };

  RunDiagnostics::RunDiagnostics(std::string_view run, bool skipPlugins) : m_path(snapshotPath(run)) {
    if (m_path.empty()) {
      return;
    }
    g_autofd int fd = ::open(m_path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
      kLog.warn("Cannot create Desktop diagnostics: {}", std::strerror(errno));
      return;
    }
    RunSnapshot initial{};
    initial.skipPlugins = skipPlugins;
    g_strlcpy(initial.build.version.data(), build_info::displayVersion().c_str(), initial.build.version.size());
    dl_iterate_phdr(findBuild, &initial.build);
    // Allocate the page before mapping it so a full runtime directory only
    // disables diagnostics. No filesystem calls on the main loop.
    if (::write(fd, &initial, sizeof(initial)) == sizeof(initial)) {
      void* mapping = ::mmap(nullptr, sizeof(initial), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
      if (mapping != MAP_FAILED) {
        m_snapshot = new (mapping) RunSnapshot(initial);
        m_fd = g_steal_fd(&fd);
        return;
      }
    }
    kLog.warn("Cannot initialize Desktop diagnostics: {}", std::strerror(errno));
    ::unlink(m_path.c_str());
  }

  RunDiagnostics::~RunDiagnostics() {
    if (m_snapshot) {
      ::munmap(m_snapshot, sizeof(RunSnapshot));
    }
    if (m_fd >= 0) {
      ::close(m_fd);
    }
  }

  void RunDiagnostics::discard() {
    if (m_snapshot && ::unlink(m_path.c_str()) < 0 && errno != ENOENT) {
      kLog.warn("Cannot discard Desktop diagnostics: {}", std::strerror(errno));
    }
  }

  void RunDiagnostics::enter(Activity activity) {
    if (!m_snapshot) {
      return;
    }
    // A fatal signal can interrupt the update. Publish both steps together.
    std::atomic_ref steps(m_snapshot->steps);
    static_assert(decltype(steps)::is_always_lock_free);
    const auto last = std::bit_cast<RunSnapshot::Steps>(steps.load(std::memory_order_relaxed)).current;
    if (last != activity) {
      steps.store(std::bit_cast<std::uint16_t>(RunSnapshot::Steps{activity, last}), std::memory_order_relaxed);
    }
  }

  void markUnresponsive(int fd, std::chrono::seconds elapsed) {
    const auto seconds = static_cast<std::uint32_t>(elapsed.count());
    if (::pwrite(fd, &seconds, sizeof(seconds), offsetof(RunSnapshot, unresponsiveSeconds)) != sizeof(seconds)) {
      kLog.warn("Cannot record Desktop restart request: {}", std::strerror(errno));
    }
  }

  std::string takeDiagnostics(std::string_view run, int status) {
    const auto path = snapshotPath(run);
    if (path.empty()) {
      return {};
    }
    g_autofd int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat info{};
    RunSnapshot snapshot{};
    if (fd < 0
        || ::fstat(fd, &info) != 0
        || !S_ISREG(info.st_mode)
        || info.st_uid != getuid()
        || (info.st_mode & 0077) != 0
        || info.st_nlink != 1
        || info.st_size != sizeof(snapshot)
        || ::read(fd, &snapshot, sizeof(snapshot)) != sizeof(snapshot)
        || snapshot.signature != kSignature
        || snapshot.skipPlugins > 1
        || snapshot.build.version.back() != '\0'
        || snapshot.build.size > snapshot.build.id.size()) {
      return {};
    }
    if (::unlink(path.c_str()) < 0 && errno != ENOENT) {
      kLog.warn("Cannot remove Desktop diagnostics: {}", std::strerror(errno));
    }

    const std::string_view version(snapshot.build.version.data());
    if (version.empty() || version.find_first_of("\r\n") != std::string_view::npos) {
      return {};
    }
    auto details = std::format("Pollen Desktop {}\n", version);
    // A shell wait status alone never proves that the user chose Restart.
    if (status == 128 + SIGKILL && snapshot.unresponsiveSeconds > 0) {
      details += std::format("Restart requested after {} s without a response\n", snapshot.unresponsiveSeconds);
    }
    const auto steps = std::bit_cast<RunSnapshot::Steps>(snapshot.steps);
    if (const auto current = describe(steps.current); !current.empty()) {
      details += std::format("Last activity: {}\n", current);
    }
    if (const auto previous = describe(steps.previous); !previous.empty()) {
      details += std::format("Previous activity: {}\n", previous);
    }
    details += snapshot.skipPlugins ? "Plugins: Temporarily disabled\n" : "Plugins: Normal startup\n";
    if (snapshot.build.size) {
      details += "Build ID: ";
      for (const auto byte : std::span(snapshot.build.id).first(snapshot.build.size)) {
        details += std::format("{:02x}", byte);
      }
      details += '\n';
    }
    return details;
  }
} // namespace pollen::desktop::recovery
