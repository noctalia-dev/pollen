#include "shell/desktop/icons/desktop_previews.h"

#include "core/deferred_call.h"
#include "render/core/async_texture_cache.h"
#include "system/process/process.h"

#include <algorithm>
#include <glib.h>
#include <set>
#include <utility>

DesktopPreviews::DesktopPreviews(std::function<void()> ready)
    : m_ready(std::move(ready)), m_available(process::commandExists("ffmpeg")) {}

DesktopPreviews::~DesktopPreviews() {
  if (m_cancel) {
    m_cancel->store(true);
  }
}

DesktopPreviews::Source DesktopPreviews::acquire(const DesktopFile& file) {
  if (!file.preview) {
    return {};
  }
  if (auto it = m_entries.find(file.path); it != m_entries.end()) {
    return it->second.source;
  }
  auto source = std::make_shared<std::string>(file.preview->path);
  m_entries.emplace(file.path, Entry{*file.preview, file.inode, source});
  if (source->empty() && m_available) {
    m_queue.push_back({file.path, source});
    startNext();
  }
  return source;
}

void DesktopPreviews::reconcile(std::span<const DesktopFile> files, AsyncTextureCache* cache) {
  std::set<std::filesystem::path> current;
  for (const auto& file : files) {
    auto it = m_entries.find(file.path);
    if (it != m_entries.end() && it->second.inode == file.inode && it->second.preview == file.preview) {
      current.insert(file.path);
    }
  }
  std::erase_if(m_entries, [&](const auto& entry) {
    if (current.contains(entry.first)) {
      return false;
    }
    if (cache && !entry.second.preview.path.empty()) {
      cache->invalidatePath(entry.second.preview.path);
    }
    return true;
  });
}

void DesktopPreviews::releaseUnusedFrames() {
  // Only tiles on screen need generated video frames. Pending jobs hold weak references.
  std::erase_if(m_entries, [](const auto& entry) {
    return entry.second.preview.path.empty() && entry.second.source.use_count() == 1;
  });
}

void DesktopPreviews::startNext() {
  // Process one frame at a time even on a desktop full of recordings.
  while (!m_cancel && !m_queue.empty()) {
    auto job = std::move(m_queue.front());
    m_queue.pop_front();
    if (job.source.expired()) {
      continue;
    }
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    auto finished = [this, cancel = m_cancel, source = job.source](process::RunResult result) {
      std::string frame;
      if (result && !result.outTruncated && !result.out.empty()) {
        g_autofree char* data = g_base64_encode(reinterpret_cast<const guchar*>(result.out.data()), result.out.size());
        frame = std::string("data:image/png;base64,") + data;
      }
      DeferredCall::callLater([this, cancel, source, frame = std::move(frame)] mutable {
        if (cancel->load()) {
          return;
        }
        m_cancel.reset();
        if (auto target = source.lock(); target && !frame.empty()) {
          *target = std::move(frame);
          m_ready();
        }
        startNext();
      });
    };
    const std::vector<std::string> args{
        "ffmpeg",
        "-nostdin",
        "-loglevel",
        "error",
        "-protocol_whitelist",
        "file",
        "-threads",
        "1",
        "-i",
        job.path.string(),
        "-map",
        "0:v:0",
        "-frames:v",
        "1",
        "-an",
        "-sn",
        "-vf",
        "scale=128:128:force_original_aspect_ratio=decrease",
        "-threads",
        "1",
        "-f",
        "image2pipe",
        "-vcodec",
        "png",
        "pipe:1"
    };
    if (!process::runAsync(
            args, {.onExit = std::move(finished)},
            {.timeout = std::chrono::seconds(5), .maxOutputBytes = 128 * 1024, .cancel = m_cancel}
        )) {
      m_cancel.reset();
    }
  }
}
