#include "render/text/font_registry.h"

#include "core/log.h"

#include <algorithm>
#include <atomic>
#include <fontconfig/fontconfig.h>
#include <mutex>
#include <utility>
#include <vector>

namespace text {

  namespace {

    constexpr Logger kLog("font-registry");

    struct Registry {
      std::mutex registering; // held while building, so registrations cannot drop each other's font
      std::vector<std::string> files;
      std::mutex publishing; // guards config only, so readers never wait for a build
      std::shared_ptr<FcConfig> config;
    };

    Registry& registry() {
      static Registry r;
      return r;
    }

    std::shared_ptr<FcConfig> buildConfig(const std::vector<std::string>& files) {
      std::shared_ptr<FcConfig> config(FcInitLoadConfigAndFonts(), [](FcConfig* c) {
        if (c != nullptr) {
          FcConfigDestroy(c);
        }
      });
      if (config == nullptr) {
        return nullptr;
      }
      for (const auto& file : files) {
        // An earlier font whose file has since gone must not block the new one, which is last.
        if (!FcConfigAppFontAddFile(config.get(), reinterpret_cast<const FcChar8*>(file.c_str()))
            && &file == &files.back()) {
          return nullptr;
        }
      }
      return config;
    }

    std::atomic<std::uint64_t>& generation() {
      static std::atomic<std::uint64_t> g{0};
      return g;
    }

  } // namespace

  std::string registerFontFile(const std::filesystem::path& path) {
    auto& fonts = registry();
    const std::scoped_lock lock(fonts.registering);
    const auto pathStr = path.string();
    if (!std::ranges::contains(fonts.files, pathStr)) {
      fonts.files.push_back(pathStr);
      auto config = buildConfig(fonts.files);
      if (config == nullptr) {
        fonts.files.pop_back();
        kLog.warn("failed to register font file: {}", pathStr);
        return {};
      }
      {
        const std::scoped_lock publish(fonts.publishing);
        fonts.config = std::move(config);
      }
      // Release: whoever reads the new generation also gets the new config.
      generation().fetch_add(1, std::memory_order_release);
    }

    FcFontSet* fontSet = FcFontSetCreate();
    FcStrSet* dirs = FcStrSetCreate();
    if (!fontSet || !dirs) {
      if (dirs) {
        FcStrSetDestroy(dirs);
      }
      if (fontSet) {
        FcFontSetDestroy(fontSet);
      }
      kLog.warn("failed to allocate font scan state for: {}", pathStr);
      return {};
    }

    if (!FcFileScan(fontSet, dirs, nullptr, nullptr, reinterpret_cast<const FcChar8*>(pathStr.c_str()), FcTrue)
        || fontSet->nfont <= 0) {
      kLog.warn("failed to query font family from: {}", pathStr);
      FcStrSetDestroy(dirs);
      FcFontSetDestroy(fontSet);
      return {};
    }

    FcChar8* family = nullptr;
    FcPatternGetString(fontSet->fonts[0], FC_FAMILY, 0, &family);
    std::string result = family ? reinterpret_cast<const char*>(family) : "";
    FcStrSetDestroy(dirs);
    FcFontSetDestroy(fontSet);
    return result;
  }

  std::shared_ptr<FcConfig> fontConfig() {
    auto& fonts = registry();
    const std::scoped_lock lock(fonts.publishing);
    return fonts.config;
  }

  std::uint64_t fontConfigGeneration() { return generation().load(std::memory_order_acquire); }

} // namespace text
