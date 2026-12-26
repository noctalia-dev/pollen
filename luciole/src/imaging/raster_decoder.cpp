#include "imaging/raster_decoder.h"

#include "imaging/image_limits.h"
#include "render/codecs/codecs.h"

#include <filesystem>
#include <fstream>

std::expected<std::vector<std::uint8_t>, std::string> luciole::readEncodedImageFile(const std::string& path) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) {
    return std::unexpected("image path is not a regular file");
  }
  const auto length = std::filesystem::file_size(path, error);
  if (error || length == 0 || length > kMaxEncodedImageBytes) {
    return std::unexpected("encoded image exceeds its budget");
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
  std::ifstream stream(path, std::ios::binary);
  if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
    return std::unexpected("cannot read image file");
  }
  return bytes;
}

std::expected<LoadedImageFile, std::string> luciole::decodeRasterImage(
    std::span<const std::uint8_t> bytes, int target, std::uint64_t maxPixels, GCancellable* cancellable
) {
  if (bytes.empty() || target < 1 || target > kMaxImageSide || !maxPixels) {
    return std::unexpected("invalid image decode input");
  }
  if (g_cancellable_is_cancelled(cancellable)) {
    return std::unexpected("image decode cancelled");
  }
  return codecs::loadRasterImage(bytes, target, false, static_cast<std::size_t>(maxPixels));
}
