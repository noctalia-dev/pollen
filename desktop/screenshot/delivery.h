#pragma once

#include "config/config_types.h"
#include "screenshot/captured_image.h"
#include "screenshot/options.h"
#include "shell/wayland/clipboard_service.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>

class ClipboardService;
class ConfigService;
class NotificationManager;

namespace screenshot {

  // Hands finished screenshots to their outputs: encodes and saves them on a worker thread (in capture
  // order), offers the PNG to the clipboard, pipes it to a command, and posts the saved/failed notifications
  // with their Open, Show in folder, Annotate and Delete actions.
  class Delivery {
  public:
    using AnnotateCallback = std::function<void(const std::filesystem::path& path)>;

    Delivery(
        NotificationManager& notifications, ConfigService& configService, ClipboardService* clipboard,
        AnnotateCallback annotate
    );
    // Queued screenshots are still encoded and saved; their main-thread callbacks are dropped.
    ~Delivery();

    Delivery(const Delivery&) = delete;
    Delivery& operator=(const Delivery&) = delete;

    // Encodes on the worker. The clipboard gets the PNG on the main thread as soon as it is encoded; the
    // file is encoded and saved afterwards, then the notification and the pipe follow on the main thread.
    // onDone runs on the main thread with whether any output was delivered.
    void deliver(
        RgbaImage image, const DeliveryOptions& options, std::optional<std::filesystem::path> destPath,
        std::function<void(bool)> onDone = {}
    );
    // A free file name for `labelBase` in the output directory, skipping names in flight and `heldByEditor`.
    [[nodiscard]] std::filesystem::path makePath(
        const DeliveryOptions& options, const std::string& labelBase, int suffix,
        const std::optional<std::filesystem::path>& heldByEditor
    ) const;
    void notifyError(const std::string& message);

  private:
    struct Progress;

    void runOnWorker(std::function<void()> job);
    void workerLoop();
    void releasePath(const std::optional<std::filesystem::path>& path);
    void copyToClipboard(Progress& progress);
    bool complete(
        Progress& progress, const DeliveryOptions& options, const std::optional<std::filesystem::path>& destPath,
        const std::optional<std::filesystem::path>& savedPath, const std::string& saveError
    );
    // clipboardCopy: the PNG put on the clipboard with this capture, forgotten again by Delete.
    void notifySaved(
        const std::filesystem::path& path, int width, int height, std::optional<ClipboardFingerprint> clipboardCopy
    );
    void
    deleteSavedScreenshot(const std::filesystem::path& path, const std::optional<ClipboardFingerprint>& clipboardCopy);

    NotificationManager& m_notifications;
    ConfigService& m_configService;
    ClipboardService* m_clipboard = nullptr;
    AnnotateCallback m_annotate;
    // Destinations handed to the worker and not yet reported back.
    std::multiset<std::filesystem::path> m_pathsInFlight;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<std::function<void()>> m_jobs;
    bool m_shutdown = false;
    // Encoding a large screenshot takes from a fraction of a second (PNG) to seconds (lossless WebP), so it
    // runs here instead of blocking the main loop.
    std::thread m_worker;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  };

} // namespace screenshot
