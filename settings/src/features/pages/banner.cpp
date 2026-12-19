#include "core/files/resource_paths.h"
#include "core/log.h"
#include "features/pages/preview.h"
#include "render/codecs/svg_rasterizer.h"
#include "render/core/texture_manager.h"
#include "ui/controls/image.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"

#include <algorithm>
#include <format>

namespace pollen {
  namespace {
    std::string bannerStyles() {
      auto style = [](std::string_view role, Color color) {
        return std::format(
            ".{0}{{fill:{1} !important}} .stroke-{0}{{stroke:{1} !important}}\n", role, formatRgbHex(color)
        );
      };
      return style("base", palette.surfaceContainerLow)
          + style("ink", palette.primary)
          + style("glow", lerpColor(palette.tertiary, palette.onSurface, .31F))
          + style("shade", lerpColor(palette.surface, palette.primary, .18F))
          + style("muted", lerpColor(palette.primary, palette.surfaceContainerLow, .50F));
    }
  } // namespace

  std::unique_ptr<Box> categoryBanner(Renderer& renderer, const Domain& domain, float width) {
    using namespace parts;
    constexpr float height = 116;
    auto header = box(ColorRole::SurfaceContainerLow, width, height, Style::radiusXl);
    const float w = std::min(460.F, width * .54F);
    const auto path = paths::assetPath("banners/" + domain.id + ".svg");
    const auto art = codecs::rasterizeSvg(FileUtils::readBinaryFile(path.string()), 920, bannerStyles());
    if (art) {
      auto image = ui::image({.fit = ImageFit::Cover, .radius = Style::radiusXl, .width = w, .height = height});
      image->setSourceRaw(
          renderer, art->rgba.data(), art->rgba.size(), art->width, art->height, art->width * 4, PixmapFormat::RGBA
      );
      place(*header, std::move(image), width - w, 0);
    } else {
      logWarn("Unable to load {}: {}", path.string(), art.error());
    }
    place(
        *header, text(domain.title(), Style::fontSizeHeader * 1.35F, ColorRole::OnSurface, FontWeight::SemiBold), 24, 23
    );
    auto description = text(domain.summary(), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    description->setMaxWidth(width - w * .87F - 36);
    place(*header, std::move(description), 24, 65);
    return header;
  }
} // namespace pollen
