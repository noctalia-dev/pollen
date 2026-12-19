#pragma once

#include <cstdint>
#include <string>

enum class StorageKeySource : std::uint8_t {
  SecretService = 0,
  File = 1,
};

struct StorageConfig {
  StorageKeySource keySource = StorageKeySource::SecretService;
  std::string keyFile;

  bool operator==(const StorageConfig&) const = default;
};
