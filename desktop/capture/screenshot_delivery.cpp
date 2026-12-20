#include "capture/screenshot_delivery.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "net/url_open.h"
#include "notification/notification_manager.h"
#include "render/codecs/image_encoder.h"
#include "shell/wayland/clipboard_service.h"
#include "time/time_format.h"
#include "util/file_utils.h"

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <gio/gio.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace {

  constexpr Logger kLog("screenshot");
  constexpr const char* kScreenshotPathEnv = "POLLEN_DESKTOP_SCREENSHOT_PATH";

  using capture::ScreenshotOutputOptions;

  NotificationImageData colorDiscImage(const capture::PickedColor& color) {
    constexpr int kSize = 64;
    constexpr float kCenter = static_cast<float>(kSize) * 0.5F;
    constexpr float kRadius = kCenter - 1.0F;
    constexpr float kRingWidth = 2.0F;
    constexpr float kRingMix = 0.35F;

    const std::array<float, 3> fill{
        static_cast<float>(color.r), static_cast<float>(color.g), static_cast<float>(color.b)
    };
    // readableTextColorForBackground is opaque black or white, so its red channel picks the ring's direction.
    const float ringTarget = readableTextColorForBackground(color.color()).r * 255.0F;

    NotificationImageData image{
        .width = kSize,
        .height = kSize,
        .rowStride = kSize * 4,
        .hasAlpha = true,
        .bitsPerSample = 8,
        .channels = 4,
    };
    image.data.resize(static_cast<std::size_t>(kSize) * kSize * 4U);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const float dx = static_cast<float>(x) + 0.5F - kCenter;
        const float dy = static_cast<float>(y) + 0.5F - kCenter;
        const float distance = std::sqrt((dx * dx) + (dy * dy));
        const float coverage = std::clamp(kRadius - distance + 0.5F, 0.0F, 1.0F);
        const float ring = std::clamp(distance - (kRadius - kRingWidth) + 0.5F, 0.0F, 1.0F) * kRingMix;
        auto* out = image.data.data() + ((static_cast<std::size_t>(y) * kSize) + static_cast<std::size_t>(x)) * 4U;
        for (std::size_t c = 0; c < fill.size(); ++c) {
          out[c] = static_cast<std::uint8_t>(std::lround(fill[c] + ((ringTarget - fill[c]) * ring)));
        }
        out[3] = static_cast<std::uint8_t>(std::lround(coverage * 255.0F));
      }
    }
    return image;
  }

  std::string_view defaultFilenamePattern() { return "screenshot_%Y%m%d_%H%M%S"; }
  std::string_view screenshotExtension(ScreenshotFormat format) {
    switch (format) {
    case ScreenshotFormat::Png:
      return ".png";
    case ScreenshotFormat::Jpeg:
      return ".jpg";
    case ScreenshotFormat::Webp:
      return ".webp";
    case ScreenshotFormat::Jxl:
      return ".jxl";
    }
    return ".png";
  }

  std::vector<std::uint8_t>
  encodeScreenshotFile(const ScreencopyImage& image, ScreenshotFormat format, int quality, std::string* errorOut) {
    switch (format) {
    case ScreenshotFormat::Png:
      return encodePng(image.rgba.data(), image.width, image.height, errorOut);
    case ScreenshotFormat::Jpeg:
      return encodeJpeg(image.rgba.data(), image.width, image.height, quality, errorOut);
    case ScreenshotFormat::Webp:
      return encodeWebp(image.rgba.data(), image.width, image.height, quality, errorOut);
    case ScreenshotFormat::Jxl:
      return encodeJxl(image.rgba.data(), image.width, image.height, quality, errorOut);
    }
    return {};
  }

  std::string
  formatFilenameStem(std::string_view pattern, const std::string& labelBase, int suffix, bool appendModeSuffix) {
    const auto now = std::chrono::system_clock::now();
    const auto unixSeconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const std::string_view resolvedPattern = pattern.empty() ? defaultFilenamePattern() : pattern;
    std::string stem = formatLocalUnixTime(unixSeconds, resolvedPattern);
    if (stem.empty()) {
      stem = "screenshot";
    }

    if (suffix > 0) {
      stem += '-';
      stem += std::to_string(suffix);
    }
    if (appendModeSuffix && labelBase != "screenshot") {
      stem += '-';
      stem += labelBase;
    }
    return stem;
  }

  void attachStdioToDevNull() {
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, STDOUT_FILENO);
      ::dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO) {
        ::close(devnull);
      }
    }
  }

  bool writeAll(int fd, const std::uint8_t* data, std::size_t size) {
    std::size_t offset = 0;
    while (offset < size) {
      const ssize_t written = ::write(fd, data + offset, size - offset);
      if (written < 0) {
        if (errno == EINTR) {
          continue;
        }
        return false;
      }
      if (written == 0) {
        return false;
      }
      offset += static_cast<std::size_t>(written);
    }
    return true;
  }

  void pipePngToCommandAsync(
      std::string command, std::vector<std::uint8_t> png, const std::optional<std::filesystem::path>& screenshotPath
  ) {
    if (command.empty() || png.empty()) {
      return;
    }
    std::string screenshotPathString = screenshotPath.has_value() ? screenshotPath->string() : std::string{};

    std::thread([command = std::move(command), png = std::move(png),
                 screenshotPathString = std::move(screenshotPathString)] {
      // Block SIGPIPE on this thread so a command that stops reading stdin makes
      // write() fail with EPIPE instead of terminating the whole process.
      sigset_t pipeMask;
      sigemptyset(&pipeMask);
      sigaddset(&pipeMask, SIGPIPE);
      pthread_sigmask(SIG_BLOCK, &pipeMask, nullptr);

      int stdinPipe[2] = {-1, -1};
      if (::pipe2(stdinPipe, O_CLOEXEC) != 0) {
        kLog.warn("screenshot pipe: failed to create stdin pipe");
        return;
      }

      const pid_t child = ::fork();
      if (child < 0) {
        kLog.warn("screenshot pipe: fork failed");
        ::close(stdinPipe[0]);
        ::close(stdinPipe[1]);
        return;
      }

      if (child == 0) {
        ::close(stdinPipe[1]);
        if (::dup2(stdinPipe[0], STDIN_FILENO) < 0) {
          ::_exit(126);
        }
        ::close(stdinPipe[0]);
        attachStdioToDevNull();
        if (screenshotPathString.empty()) {
          ::unsetenv(kScreenshotPathEnv);
        } else if (::setenv(kScreenshotPathEnv, screenshotPathString.c_str(), 1) != 0) {
          ::_exit(126);
        }
        // Restore default SIGPIPE handling for the spawned command.
        ::signal(SIGPIPE, SIG_DFL);
        pthread_sigmask(SIG_UNBLOCK, &pipeMask, nullptr);
        const char* argv[] = {"/bin/sh", "-lc", command.c_str(), nullptr};
        ::execv("/bin/sh", const_cast<char* const*>(argv));
        ::_exit(127);
      }

      ::close(stdinPipe[0]);
      const bool wrote = writeAll(stdinPipe[1], png.data(), png.size());
      ::close(stdinPipe[1]);
      if (!wrote) {
        kLog.warn("screenshot pipe: failed to write PNG to command stdin");
      }

      int status = 0;
      while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
      }
      if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        kLog.warn("screenshot pipe: command exited with status {}", status);
      }
    }).detach();
  }

} // namespace

namespace capture {

  ScreenshotOutputOptions screenshotOutputOptions(const Config& config) {
    const auto& screenshot = config.shell.screenshot;
    ScreenshotOutputOptions options;
    options.saveToFile = screenshot.saveToFile;
    options.copyToClipboard = screenshot.copyToClipboard;
    options.pipeToCommand = screenshot.pipeToCommand;
    options.freezeScreen = screenshot.freezeScreen;
    options.confirmRegion = screenshot.confirmRegion;
    options.rememberLastRegion = screenshot.rememberLastRegion;
    options.showCursor = screenshot.showCursor;
    options.annotate = screenshot.annotate;
    options.skipAnnotateOnCopySave = screenshot.skipAnnotateOnCopySave;
    options.pipeCommand = screenshot.pipeCommand;
    options.directory = screenshot.directory;
    options.filenamePattern = screenshot.filenamePattern;
    options.appendModeSuffix = screenshot.appendModeSuffix;
    options.format = screenshot.format;
    options.quality = screenshot.quality;
    return options;
  }

  bool hasAnyOutput(const ScreenshotOutputOptions& options) {
    return options.saveToFile || options.copyToClipboard || (options.pipeToCommand && !options.pipeCommand.empty());
  }

  bool needsScreenshotPath(const ScreenshotOutputOptions& options) {
    return options.saveToFile || (options.pipeToCommand && !options.pipeCommand.empty());
  }

  ScreenshotDelivery::ScreenshotDelivery(
      NotificationManager& notifications, ConfigService& configService, ClipboardService* clipboard,
      AnnotateCallback annotate
  )
      : m_notifications(notifications), m_configService(configService), m_clipboard(clipboard),
        m_annotate(std::move(annotate)) {}

  ScreenshotDelivery::~ScreenshotDelivery() {
    {
      std::scoped_lock lock(m_mutex);
      m_shutdown = true;
    }
    m_cv.notify_all();
    // Queued screenshots are still encoded and saved; their main-thread callbacks are dropped via m_lifetime.
    if (m_worker.joinable()) {
      m_worker.join();
    }
  }

  void ScreenshotDelivery::runOnWorker(std::function<void()> job) {
    {
      std::scoped_lock lock(m_mutex);
      m_jobs.push_back(std::move(job));
    }
    if (!m_worker.joinable()) {
      m_worker = std::thread([this] { workerLoop(); });
    }
    m_cv.notify_one();
  }

  void ScreenshotDelivery::workerLoop() {
    for (;;) {
      std::function<void()> job;
      {
        std::unique_lock lock(m_mutex);
        m_cv.wait(lock, [this] { return m_shutdown || !m_jobs.empty(); });
        if (m_jobs.empty()) {
          return;
        }
        job = std::move(m_jobs.front());
        m_jobs.pop_front();
      }
      job();
    }
  }

  struct ScreenshotDelivery::Progress {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> png;
    std::optional<ClipboardFingerprint> clipboardCopy;
    std::string clipboardError;
  };

  void ScreenshotDelivery::deliver(
      ScreencopyImage image, const ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath,
      std::function<void(bool)> onDone
  ) {
    // The file appears only when the worker writes it; keep makeScreenshotPath() off this name until then.
    if (destPath.has_value()) {
      m_pathsInFlight.insert(*destPath);
    }
    runOnWorker([this, alive = std::weak_ptr<int>(m_lifetime), image = std::move(image), options,
                 destPath = std::move(destPath), onDone = std::move(onDone)] mutable {
      if (options.backdrop.has_value()) {
        image = applyScreenshotBackdrop(image, *options.backdrop);
      }

      const bool saveFile = options.saveToFile && destPath.has_value();
      const bool pipe = options.pipeToCommand && !options.pipeCommand.empty();
      // Clipboard and pipe consumers always receive PNG; only the saved file uses the configured format.
      const bool needsPng = options.copyToClipboard || pipe || (saveFile && options.format == ScreenshotFormat::Png);

      // Written by the worker before each hand-off, read and updated only by the main-thread steps below.
      auto progress = std::make_shared<Progress>();
      progress->width = image.width;
      progress->height = image.height;

      if (needsPng) {
        std::string encodeError;
        progress->png = encodePng(image.rgba.data(), image.width, image.height, &encodeError);
        if (progress->png.empty()) {
          kLog.warn("screenshot encode failed: {}", encodeError);
          DeferredCall::callLater([this, alive, destPath = std::move(destPath), encodeError = std::move(encodeError),
                                   onDone = std::move(onDone)] {
            if (alive.expired()) {
              return;
            }
            releasePath(destPath);
            notifyError(encodeError.empty() ? "Failed to encode screenshot" : encodeError);
            if (onDone) {
              onDone(false);
            }
          });
          return;
        }
      }

      // Offer the clipboard copy as soon as its PNG exists, before the file is encoded and written.
      if (options.copyToClipboard) {
        DeferredCall::callLater([this, alive, progress] {
          if (!alive.expired()) {
            copyToClipboard(*progress);
          }
        });
      }

      if (destPath.has_value()) {
        std::error_code ec;
        std::filesystem::create_directories(destPath->parent_path(), ec);
        if (ec) {
          kLog.warn("screenshot directory create failed: {}", destPath->parent_path().string());
        }
      }

      std::optional<std::filesystem::path> savedPath;
      std::string saveError;
      if (saveFile) {
        std::string encodeError;
        std::vector<std::uint8_t> encoded;
        if (options.format != ScreenshotFormat::Png) {
          encoded = encodeScreenshotFile(image, options.format, options.quality, &encodeError);
        }
        const std::vector<std::uint8_t>& fileBytes = options.format == ScreenshotFormat::Png ? progress->png : encoded;
        if (fileBytes.empty()) {
          kLog.warn("screenshot encode failed: {}", encodeError);
          saveError = encodeError.empty() ? "Failed to encode screenshot" : encodeError;
        } else {
          std::ofstream out(*destPath, std::ios::binary | std::ios::trunc);
          out.write(reinterpret_cast<const char*>(fileBytes.data()), static_cast<std::streamsize>(fileBytes.size()));
          if (!out) {
            kLog.warn("screenshot write failed: {}", destPath->string());
            saveError = "Failed to save screenshot";
          } else {
            savedPath = *destPath;
          }
        }
      }

      DeferredCall::callLater([this, alive = std::move(alive), progress = std::move(progress), options,
                               destPath = std::move(destPath), savedPath = std::move(savedPath),
                               saveError = std::move(saveError), onDone = std::move(onDone)] mutable {
        if (alive.expired()) {
          return;
        }
        releasePath(destPath);
        const bool delivered = complete(*progress, options, destPath, savedPath, saveError);
        if (onDone) {
          onDone(delivered);
        }
      });
    });
  }

  void ScreenshotDelivery::releasePath(const std::optional<std::filesystem::path>& path) {
    if (!path.has_value()) {
      return;
    }
    if (const auto it = m_pathsInFlight.find(*path); it != m_pathsInFlight.end()) {
      m_pathsInFlight.erase(it);
    }
  }

  void ScreenshotDelivery::copyToClipboard(Progress& progress) {
    if (m_clipboard == nullptr || !m_clipboard->isAvailable()) {
      kLog.warn("screenshot clipboard copy skipped: clipboard unavailable");
      progress.clipboardError = "Clipboard is not available";
    } else if (m_clipboard->copyImagePng(progress.png)) {
      progress.clipboardCopy = ClipboardFingerprint::of(progress.png);
    } else {
      kLog.warn("screenshot clipboard copy failed");
      progress.clipboardError = "Failed to copy screenshot to clipboard";
    }
  }

  bool ScreenshotDelivery::complete(
      Progress& progress, const ScreenshotOutputOptions& options, const std::optional<std::filesystem::path>& destPath,
      const std::optional<std::filesystem::path>& savedPath, const std::string& saveError
  ) {
    bool delivered = savedPath.has_value() || progress.clipboardCopy.has_value();
    const std::string& failureMessage = saveError.empty() ? progress.clipboardError : saveError;

    if (savedPath.has_value()) {
      notifySaved(*savedPath, progress.width, progress.height, progress.clipboardCopy);
    }

    if (options.pipeToCommand && !options.pipeCommand.empty()) {
      pipePngToCommandAsync(options.pipeCommand, std::move(progress.png), destPath);
      delivered = true;
    }

    if (!delivered) {
      notifyError(failureMessage.empty() ? "No screenshot output enabled" : failureMessage);
    }
    return delivered;
  }

  std::filesystem::path ScreenshotDelivery::outputDirectory(const ScreenshotOutputOptions& options) const {
    if (options.directory.empty()) {
      return FileUtils::defaultPicturesDirectory();
    }
    return FileUtils::expandUserPath(options.directory);
  }

  std::filesystem::path ScreenshotDelivery::makePath(
      const ScreenshotOutputOptions& options, const std::string& labelBase, int suffix,
      const std::optional<std::filesystem::path>& heldByEditor
  ) const {
    const auto dir = outputDirectory(options);
    const std::string_view extension = screenshotExtension(options.format);
    constexpr int kMaxCollisionSuffix = 10000;
    for (int attempt = std::max(0, suffix); attempt <= kMaxCollisionSuffix; ++attempt) {
      std::string filename = formatFilenameStem(options.filenamePattern, labelBase, attempt, options.appendModeSuffix);
      filename.append(extension);
      std::filesystem::path path = dir / filename;
      std::error_code ec;
      if (heldByEditor != path && !m_pathsInFlight.contains(path) && !std::filesystem::exists(path, ec)) {
        return path;
      }
    }
    std::string filename =
        formatFilenameStem(options.filenamePattern, labelBase, kMaxCollisionSuffix, options.appendModeSuffix);
    filename.append(extension);
    return dir / filename;
  }

  void ScreenshotDelivery::notifySaved(
      const std::filesystem::path& path, int width, int height, std::optional<ClipboardFingerprint> clipboardCopy
  ) {
    std::optional<NotificationPreview> preview;
    if (width > 0 && height > 0) {
      preview = NotificationPreview{.path = path.string(), .width = width, .height = height};
    }
    m_notifications.addOrReplace(
        NotificationRequest{
            .appName = "Pollen Desktop",
            .summary = "Screenshot saved",
            .body = path.filename().string(),
            .origin = NotificationOrigin::Internal,
            .actions =
                {"default", i18n::tr("notifications.actions.open"), "photo", i18n::tr("notifications.actions.open"),
                 "folder-open", i18n::tr("notifications.actions.show-in-folder"), "pencil",
                 i18n::tr("notifications.actions.annotate"), "trash", i18n::tr("notifications.actions.delete")},
            .actionHandler =
                [this, path, clipboardCopy](const std::string& actionKey, const std::string& activationToken) {
                  if (actionKey == "default" || actionKey == "photo") {
                    (void)net::openFile(path, activationToken);
                  } else if (actionKey == "folder-open") {
                    (void)net::revealFile(path, activationToken);
                  } else if (actionKey == "pencil") {
                    m_annotate(path);
                  } else if (actionKey == "trash") {
                    deleteSavedScreenshot(path, clipboardCopy);
                  }
                },
            .icon = std::string("pollen-glyph:screenshot"),
            .actionIcons = true,
            .preview = std::move(preview),
        }
    );
  }

  void ScreenshotDelivery::deleteSavedScreenshot(
      const std::filesystem::path& path, const std::optional<ClipboardFingerprint>& clipboardCopy
  ) {
    GFile* file = g_file_new_for_path(path.c_str());
    GError* error = nullptr;
    const bool trashed = g_file_trash(file, nullptr, &error) != FALSE;
    g_object_unref(file);
    if (!trashed) {
      const std::string message = error != nullptr ? error->message : "Failed to move screenshot to trash";
      if (error != nullptr) {
        g_error_free(error);
      }
      kLog.warn("screenshot trash failed for {}: {}", path.string(), message);
      notifyError(message);
      return;
    }
    if (clipboardCopy.has_value()
        && m_clipboard != nullptr
        && m_configService.config().shell.screenshot.deleteClearsClipboard) {
      (void)m_clipboard->forgetData(*clipboardCopy);
    }
  }

  void ScreenshotDelivery::notifyError(const std::string& message) {
    m_notifications.addInternal("Pollen Desktop", "Screenshot failed", message, Urgency::Critical);
  }

  void ScreenshotDelivery::deliverColor(const PickedColor& color) {
    std::string hex = formatRgbHex(color.color());
    if (m_clipboard == nullptr || !m_clipboard->isAvailable() || !m_clipboard->copyText(hex)) {
      kLog.warn("color pick clipboard copy failed");
      // The body still carries the value so the pick is not lost.
      m_notifications.addInternal(
          "Pollen Desktop", i18n::tr("bar.color-picker.copy-failed"), std::move(hex), Urgency::Critical,
          kDefaultNotificationTimeout, std::nullopt, colorDiscImage(color)
      );
      return;
    }
    m_notifications.addInternal(
        "Pollen Desktop", i18n::tr("bar.color-picker.copied"), std::move(hex), Urgency::Low,
        kDefaultNotificationTimeout, std::nullopt, colorDiscImage(color)
    );
  }

} // namespace capture
