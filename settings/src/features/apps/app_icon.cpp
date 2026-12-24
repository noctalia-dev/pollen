#include "features/apps/app_icon.h"

#include "icons/icon_resolver.h"
#include "render/core/renderer.h"
#include "ui/controls/image.h"
#include "ui/ui_parts.h"

#include <cmath>

namespace pollen::apps {
  namespace {
    std::unique_ptr<Node>
    iconImage(const AppIconRequest& request, float size, Renderer& renderer, const IconContext& context) {
      IconResolver::setThemeName(context.theme);
      static IconResolver resolver;
      const auto pixels = static_cast<int>(std::ceil(size * context.bufferScale));
      const auto resolved = resolver.resolveAppIcon(request, pixels);
      if (resolved.empty()) {
        return {};
      }
      auto image = ui::image({.fit = ImageFit::Contain, .width = size, .height = size});
      image->setAsyncReadyCallback(context.loaded);
      image->setSourceAppIcon(renderer, resolved, pixels);
      return image;
    }
  } // namespace

  std::unique_ptr<Node> appIcon(const Application& app, float size, Renderer& renderer, const IconContext& context) {
    if (auto image = iconImage({.appId = app.id, .desktopIcon = app.icon}, size, renderer, context)) {
      return image;
    }
    return parts::icon("apps", size, ColorRole::OnSurfaceVariant);
  }

  std::unique_ptr<Node> iconThemePreview(Renderer& renderer, std::string theme, std::function<void()> loaded) {
    const IconContext context{std::move(theme), renderer.bufferScale().x, std::move(loaded)};
    auto strip = parts::row(Style::spaceSm);
    strip->setJustify(FlexJustify::Center);
    // Themes such as Adwaita supply file type icons even when applications ship their own artwork.
    for (const char* name :
         {"folder", "user-home", "web-browser", "utilities-terminal", "accessories-text-editor", "preferences-system",
          "text-x-generic", "image-x-generic", "audio-x-generic", "video-x-generic"}) {
      if (auto image = iconImage({.desktopIcon = name, .fallbackIcon = {}}, 24, renderer, context)) {
        strip->addChild(std::move(image));
        if (strip->children().size() == 6) {
          break;
        }
      }
    }
    if (strip->children().empty()) {
      strip->addChild(
          parts::text(
              i18n::tr("settings.controls.preview-unavailable"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant
          )
      );
    }
    return strip;
  }
} // namespace pollen::apps
