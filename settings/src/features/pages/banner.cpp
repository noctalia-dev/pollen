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
    std::string illustrationStyles() {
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

  bool setIllustration(Renderer& renderer, Image& image, std::string_view asset, int size) {
    const auto path = paths::assetPath(asset);
    const auto art = codecs::rasterizeSvg(FileUtils::readBinaryFile(path.string()), size, illustrationStyles());
    if (!art) {
      logWarn("Unable to load {}: {}", path.string(), art.error());
      return false;
    }
    return image.setSourceRaw(
        renderer, art->rgba.data(), art->rgba.size(), art->width, art->height, art->width * 4, PixmapFormat::RGBA
    );
  }

  std::unique_ptr<Box> categoryBanner(Renderer& renderer, const Domain& domain, float width) {
    using namespace parts;
    constexpr float inset = 24.F;
    const float w = std::min(460.F, width * .54F);
    auto title = text(domain.title(), Style::fontSizeHeader * 1.35F, ColorRole::OnSurface, FontWeight::SemiBold, 0);
    auto description = text(domain.summary(), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
    for (auto* line : {title.get(), description.get()}) {
      line->setMaxWidth(width - w * .87F - inset - Style::spaceMd);
      line->measure(renderer);
    }
    const float copyHeight = title->height() + Style::spaceSm + description->height();
    const float height = std::max(116.F, copyHeight + 2 * Style::spaceLg);
    auto header = box(ColorRole::SurfaceContainerLow, width, height, Style::radiusXl);
    auto image = ui::image({.fit = ImageFit::Cover, .styleRadius = Style::radiusXl, .width = w, .height = height});
    if (setIllustration(renderer, *image, "banners/" + domain.id + ".svg", 920)) {
      place(*header, std::move(image), width - w, 0);
    }
    const float top = (height - copyHeight) * .5F;
    place(*header, std::move(description), inset, top + title->height() + Style::spaceSm);
    place(*header, std::move(title), inset, top);
    return header;
  }
} // namespace pollen
