#pragma once

#include "shell/desktop/icons/desktop_folder.h"

#include <atomic>
#include <deque>
#include <map>
#include <span>

class AsyncTextureCache;

// A tile keeps its source while visible. A video with no cached thumbnail starts with an empty
// source and gets a small in-memory image once the frame is available.
class DesktopPreviews {
public:
  using Source = std::shared_ptr<const std::string>;
  explicit DesktopPreviews(std::function<void()> ready);
  ~DesktopPreviews();

  Source acquire(const DesktopFile& file);
  void reconcile(std::span<const DesktopFile> files, AsyncTextureCache* cache);
  void releaseUnusedFrames();

private:
  struct Entry {
    DesktopFile::Preview preview;
    std::uint64_t inode;
    std::shared_ptr<std::string> source;
  };
  struct Job {
    std::filesystem::path path;
    std::weak_ptr<std::string> source;
  };
  void startNext();

  std::function<void()> m_ready;
  std::map<std::filesystem::path, Entry> m_entries;
  std::deque<Job> m_queue;
  std::shared_ptr<std::atomic<bool>> m_cancel;
  bool m_available;
};
