#pragma once

#include <atomic>
#include <filesystem>

// A phone for tests: mtp://TestPhone/Storage/... served from a local folder. Like gvfsd-mtp it takes whole files from
// the computer, and can neither rename items nor copy them on the device.
class LocalDevice {
public:
  // `storage` holds the files of /Storage.
  explicit LocalDevice(std::filesystem::path storage);
  ~LocalDevice();
  LocalDevice(const LocalDevice&) = delete;
  LocalDevice& operator=(const LocalDevice&) = delete;

  // The device refuses new files, as when it is full.
  void setFull(bool full) { m_full = full; }

  const std::filesystem::path& storage() const { return m_storage; }
  bool full() const { return m_full; }

private:
  std::filesystem::path m_storage;
  std::atomic<bool> m_full = false;
};
