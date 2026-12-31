#include "overview/app_icons.h"

#include "config/config.h"
#include "core/fdlimit.h"
#include "core/log.h"
#include "core/process.h"
#include "scene/cairo_buffer.h"
#include "umbriel_app_icon_paths.h"
#include "view/view.h"

extern "C" {
#include <wlr/types/wlr_buffer.h>
}

#include <algorithm>
#include <cerrno>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <filesystem>
#include <string_view>
#include <sys/mman.h>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>
#include <wayland-server-core.h>

namespace umbriel {
  namespace {
    constexpr Logger kLog("overview");
    constexpr const char* kHelper = "umbriel-app-icon";
    constexpr auto kRefreshInterval = std::chrono::seconds(10);

    // The build tree keeps the helper beside the compositor. An installed one lives in libexecdir, never beside it, so
    // Umbriel cannot start a helper from another release.
    std::string helperPath() {
      std::error_code error;
      const auto dir = std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
      const bool installed = std::filesystem::equivalent(dir, kBinDir, error);
      return (installed ? std::filesystem::path(kLibexecDir) : dir) / kHelper;
    }

    std::string_view themeKey(std::string_view key) {
      return key.size() <= 255 && !key.contains('/') && key != "." && key != ".." ? key : std::string_view{};
    }

    wlr_buffer* iconBuffer(cairo_surface_t* surface, const std::array<float, 4>& tint) {
      if (tint[3] > 0) {
        // Keep internal contrast even for fully opaque, square app icons.
        cairo_surface_flush(surface);
        auto* pixels = reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(surface));
        const int count = cairo_image_surface_get_width(surface) * cairo_image_surface_get_height(surface);
        for (int i = 0; i < count; ++i) {
          const uint32_t argb = pixels[i];
          const uint32_t alpha = argb >> 24;
          const uint32_t luma = (54 * ((argb >> 16) & 255) + 183 * ((argb >> 8) & 255) + 19 * (argb & 255)) >> 8;
          const float level = 0.45F * alpha + 0.55F * std::min(alpha, luma);
          pixels[i] = (alpha << 24)
              | (static_cast<uint32_t>(level * tint[0]) << 16)
              | (static_cast<uint32_t>(level * tint[1]) << 8)
              | static_cast<uint32_t>(level * tint[2]);
        }
        cairo_surface_mark_dirty(surface);
      }
      return createCairoBuffer(surface);
    }

    cairo_surface_t* nativeIcon(View& view, int size) {
      const auto info = view.icon().bufferInfo();
      if (!info || info->width > 1024 || info->height > 1024) {
        return nullptr;
      }
      const auto icon = view.icon().exportShm();
      if (!icon) {
        return nullptr;
      }
      const size_t length = static_cast<size_t>(icon->height) * icon->stride;
      void* data = mmap(nullptr, length, PROT_READ, MAP_PRIVATE, icon->fd, 0);
      close(icon->fd);
      if (data == MAP_FAILED) {
        return nullptr;
      }
      const auto format = icon->format == DRM_FORMAT_ARGB8888 ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24;
      cairo_surface_t* source = cairo_image_surface_create_for_data(
          static_cast<unsigned char*>(data), format, icon->width, icon->height, icon->stride
      );
      cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
      cairo_t* cr = cairo_create(surface);
      double scale = static_cast<double>(size) / std::max(icon->width, icon->height);
      cairo_translate(cr, (size - scale * icon->width) / 2, (size - scale * icon->height) / 2);
      cairo_scale(cr, scale, scale);
      cairo_set_source_surface(cr, source, 0, 0);
      cairo_paint(cr);
      const bool ok = cairo_status(cr) == CAIRO_STATUS_SUCCESS;
      cairo_destroy(cr);
      cairo_surface_destroy(source);
      munmap(data, length);
      if (!ok) {
        cairo_surface_destroy(surface);
        return nullptr;
      }
      return surface;
    }
  } // namespace

  AppIcons::AppIcons(wl_event_loop* loop, std::function<void()> loaded) : m_loop(loop), m_loaded(std::move(loaded)) {}

  AppIcons::~AppIcons() {
    if (m_idle) {
      wl_event_source_remove(m_idle);
    }
    if (m_source) {
      stopReading();
    }
  }

  AppIcons::Entry::~Entry() {
    if (buffer) {
      wlr_buffer_drop(buffer);
    }
  }

  wlr_buffer* AppIcons::get(View& view, int size, bool colorize) {
    size = std::clamp(size, 1, 256);
    const char* id = view.role().appId();
    const auto app = themeKey(id ? id : "");
    const auto name = themeKey(view.icon().name());
    const auto serial = view.icon().serial();
    const auto tint = colorize ? config().colors.textPrimary : std::array<float, 4>{};
    const auto now = Clock::now();
    auto match = std::ranges::find_if(m_entries, [&](const Entry& entry) {
      return serial == entry.serial
          && size == entry.size
          && tint == entry.tint
          && app == entry.app
          && name == entry.name;
    });
    if (match != m_entries.end()) {
      match->lastUsed = now;
      m_entries.splice(m_entries.begin(), m_entries, match);
      // Keep showing the current icon, or its absence, until the helper replies.
      if (!match->pending && now > match->requested && now - match->requested >= kRefreshInterval) {
        request(*match);
      }
      return match->buffer;
    }
    // Don't let a refresh of more cards than fit in cache continually evict and request the same icons.
    if (m_entries.size() >= 128) {
      if (m_entries.back().pending || now - m_entries.back().lastUsed < std::chrono::seconds(1)) {
        return nullptr;
      }
      m_entries.pop_back();
    }
    auto& entry = m_entries.emplace_front(std::string(app), std::string(name), serial, size, tint, now);
    if (cairo_surface_t* native = serial ? nativeIcon(view, size) : nullptr) {
      entry.buffer = iconBuffer(native, tint);
    } else {
      request(entry);
    }
    return entry.buffer;
  }

  void AppIcons::request(Entry& entry) {
    entry.pending = true;
    m_queue.push_back(&entry);
    schedule();
  }

  // Wait until the event loop is idle, so one helper serves every icon the current pass asks for.
  void AppIcons::schedule() {
    if (m_queue.empty() || !m_batch.empty() || m_idle) {
      return;
    }
    m_idle = wl_event_loop_add_idle(
        m_loop,
        [](void* data) {
          auto& self = *static_cast<AppIcons*>(data);
          self.m_idle = nullptr;
          self.start();
        },
        this
    );
  }

  void AppIcons::start() {
    m_batch = std::exchange(m_queue, {});
    const auto now = Clock::now();
    for (auto* entry : m_batch) {
      entry->requested = now;
    }
    if (!launch()) {
      for (auto* entry : m_batch) {
        entry->pending = false;
      }
      m_batch.clear();
    }
  }

  bool AppIcons::launch() {
    const auto helper = helperPath();
    if (access(helper.c_str(), X_OK) != 0) {
      if (!m_warnedMissing) {
        kLog.warn("{} not found; only icons supplied by windows are available", helper);
        m_warnedMissing = true;
      }
      return false;
    }
    std::vector<std::string> sizes;
    sizes.reserve(m_batch.size());
    std::vector<char*> args{const_cast<char*>(helper.c_str())};
    for (auto* entry : m_batch) {
      args.push_back(sizes.emplace_back(std::to_string(entry->size)).data());
      args.push_back(entry->app.data());
      args.push_back(entry->name.data());
    }
    args.push_back(nullptr);
    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) != 0) {
      return false;
    }
    const pid_t child = fork();
    if (child == 0) {
      resetChildSignalState();
      restoreFileDescriptorLimit();
      if (dup2(pipeFds[1], STDOUT_FILENO) < 0 || !closeChildFileDescriptors()) {
        _exit(1);
      }
      alarm(5);
      execv(helper.c_str(), args.data());
      _exit(1);
    }
    close(pipeFds[1]);
    if (child < 0 || fcntl(pipeFds[0], F_SETFL, O_NONBLOCK) < 0) {
      close(pipeFds[0]);
      return false;
    }
    m_source = wl_event_loop_add_fd(m_loop, pipeFds[0], WL_EVENT_READABLE, onReadable, this);
    if (!m_source) {
      close(pipeFds[0]);
      return false;
    }
    m_pipe = pipeFds[0];
    return true;
  }

  int AppIcons::onReadable(int, uint32_t, void* data) {
    auto& self = *static_cast<AppIcons*>(data);
    bool replied = false;
    while (!self.m_batch.empty()) {
      const auto result = self.readReply();
      if (result == Read::Blocked) {
        break;
      }
      replied |= result != Read::Partial;
      if (result == Read::Ended) {
        // Only the icon the helper stopped at failed. The rest get a new helper.
        self.m_queue.insert(self.m_queue.begin(), self.m_batch.begin(), self.m_batch.end());
        self.m_batch.clear();
      }
    }
    if (self.m_batch.empty()) {
      self.stopReading();
      self.schedule();
    }
    if (replied) {
      self.m_loaded();
    }
    return 0;
  }

  AppIcons::Read AppIcons::readReply() {
    auto& entry = *m_batch.front();
    if (!m_surface) {
      uint8_t found = 0;
      const ssize_t count = read(m_pipe, &found, 1);
      if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
        return Read::Blocked;
      }
      if (count == 1 && found) {
        m_surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, entry.size, entry.size);
        m_received = 0;
        if (cairo_surface_status(m_surface) == CAIRO_STATUS_SUCCESS) {
          return Read::Partial;
        }
      }
      finishIcon(false);
      return count == 1 && !found ? Read::Finished : Read::Ended;
    }
    const size_t total = sizeof(uint32_t) * entry.size * entry.size;
    const ssize_t count = read(m_pipe, cairo_image_surface_get_data(m_surface) + m_received, total - m_received);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
      return Read::Blocked;
    }
    if (count <= 0) {
      finishIcon(false);
      return Read::Ended;
    }
    m_received += static_cast<size_t>(count);
    if (m_received < total) {
      return Read::Partial;
    }
    finishIcon(true);
    return Read::Finished;
  }

  void AppIcons::finishIcon(bool complete) {
    auto& entry = *m_batch.front();
    m_batch.pop_front();
    entry.pending = false;
    auto* surface = std::exchange(m_surface, nullptr);
    if (complete) {
      cairo_surface_mark_dirty(surface);
      if (auto* buffer = iconBuffer(surface, entry.tint)) {
        if (entry.buffer) {
          wlr_buffer_drop(entry.buffer);
        }
        entry.buffer = buffer;
      }
    } else if (surface) {
      cairo_surface_destroy(surface);
    }
  }

  void AppIcons::stopReading() {
    wl_event_source_remove(std::exchange(m_source, nullptr));
    close(std::exchange(m_pipe, -1));
    if (auto* surface = std::exchange(m_surface, nullptr)) {
      cairo_surface_destroy(surface);
    }
  }
} // namespace umbriel
