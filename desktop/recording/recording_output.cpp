#include "recording/recording_output.h"

#include "core/log.h"
#include "time/time_format.h"

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fcntl.h>
#include <format>
#include <glib.h>
#include <unistd.h>
#include <utility>

namespace recording {
  namespace fs = std::filesystem;
  namespace {
    constexpr Logger kLog("recording");
    bool hasData(const fs::path& file) {
      std::error_code ec;
      return fs::file_size(file, ec) > 0 && !ec;
    }

    RecorderService::Outcome filenameStem(std::string_view pattern, std::string_view extension) {
      if (pattern.size() > NAME_MAX || pattern.contains('\0')) {
        return std::unexpected("Invalid recording filename pattern");
      }
      auto stem = formatLocalTime(pattern);
      if (stem.size() + extension.size() > NAME_MAX) {
        return std::unexpected("Choose a shorter recording filename pattern");
      }
      // Some date formats expand to slashes. Check the result before joining it to the output folder.
      if (stem.empty() || stem == "." || stem == ".." || stem.find_first_of("/\r\n\t") != std::string::npos) {
        return std::unexpected("Choose a filename pattern without folders or line breaks");
      }
      return stem;
    }

    RecorderService::Outcome reserve(
        const fs::path& directory, std::string_view prefix, const std::string& extension, std::string_view pattern
    ) {
      if (!pattern.empty()) {
        const auto stem = filenameStem(pattern, extension);
        if (!stem) {
          return std::unexpected(stem.error());
        }
        for (int attempt = 0; attempt <= 10000; ++attempt) {
          const auto suffix = attempt == 0 ? std::string{} : std::format("-{}", attempt);
          const auto file = directory / std::format("{}{}{}", *stem, suffix, extension);
          const int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
          if (fd >= 0) {
            ::close(fd);
            return file.string();
          }
          if (errno != EEXIST) {
            return std::unexpected("Cannot create a file with the selected recording filename pattern");
          }
        }
        return std::unexpected("Too many recordings with the same filename");
      }
      auto name =
          (directory / std::format("{} {}{}", prefix, formatLocalTime("%Y-%m-%d %H-%M-%S XXXXXX"), extension)).string();
      const int fd = ::mkostemps(name.data(), static_cast<int>(extension.size()), O_CLOEXEC);
      if (fd < 0) {
        return std::unexpected("Cannot create a file in the recording folder");
      }
      ::close(fd);
      return name;
    }
  } // namespace

  RecorderService::Result Output::prepare(
      const pollen::desktop::RecordingConfig& config, std::string_view container, RecorderService::Mode mode
  ) {
    fs::path directory = config.directory;
    if (directory.empty()) {
      const char* videos = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);
      directory = (videos ? fs::path(videos) : fs::path(g_get_home_dir()) / "Videos") / "Recordings";
    }
    if (!directory.is_absolute() || directory.native().contains('\0')) {
      return std::unexpected("Choose an absolute path for the recording folder");
    }
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
      return std::unexpected("Cannot create the recording folder: " + ec.message());
    }
    m_extension = std::string(".") + std::string(container);
    m_replay = mode == RecorderService::Mode::Replay;
    if (m_replay) {
      m_replayPattern = config.replayFilenamePattern;
      if (!m_replayPattern.empty()) {
        if (auto stem = filenameStem(m_replayPattern, m_extension); !stem) {
          return std::unexpected(stem.error());
        }
      }
      auto pattern = (directory / ".pollen-replay-XXXXXX").string();
      if (!::mkdtemp(pattern.data())) {
        return std::unexpected("Cannot create a replay folder in the recording folder");
      }
      m_path = std::move(pattern);
    } else {
      auto file = reserve(directory, "Recording", m_extension, config.filenamePattern);
      if (!file) {
        return std::unexpected(file.error());
      }
      m_path = std::move(*file);
      const auto stamp = fs::last_write_time(m_path, ec);
      if (!ec) {
        m_reservedAt = stamp;
      }
    }
    return {};
  }

  Output::~Output() {
    if (m_path.empty()) {
      return;
    }
    if (m_replay) {
      // Never delete a clip if the recorder exited before acknowledging it.
      if (::rmdir(m_path.c_str()) != 0) {
        kLog.warn("Could not remove temporary replay folder {}", m_path);
      }
    } else if (!saved()) {
      ::unlink(m_path.c_str());
    }
  }

  bool Output::started() const {
    // A quiet stream may buffer every byte until stop. GSR still truncates
    // the file when the picker closes (desktop-recorder, test_buffered_output).
    std::error_code ec;
    const auto modified = fs::last_write_time(m_path, ec);
    return (m_reservedAt && !ec && modified != *m_reservedAt) || saved();
  }

  bool Output::saved() const { return !m_replay && hasData(m_path); }

  RecorderService::Outcome Output::publishReplay(const fs::path& file) const {
    std::error_code ec;
    if (!m_replay
        || file.native().contains('\0')
        || file.parent_path() != m_path
        || file.extension() != m_extension
        || !fs::is_regular_file(fs::symlink_status(file, ec))
        || !hasData(file)) {
      return std::unexpected("GPU Screen Recorder did not return a valid replay file");
    }
    // Keep clips as private as ordinary recordings when moving them out of the session folder.
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, ec);
    if (ec) {
      return std::unexpected("Cannot set replay file permissions. Clip left at " + file.string());
    }
    // Two saves can share GSR's second-resolution filename (test_replay).
    auto target = reserve(fs::path(m_path).parent_path(), "Replay", m_extension, m_replayPattern);
    if (!target) {
      return std::unexpected(target.error() + ". Clip left at " + file.string());
    }
    fs::rename(file, *target, ec);
    if (ec) {
      ::unlink(target->c_str());
      return std::unexpected("Cannot move the saved replay from " + file.string() + ": " + ec.message());
    }
    return target;
  }
} // namespace recording
