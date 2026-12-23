#include "features/apps/app_icon.h"

#include "icons/icon_resolver.h"
#include "ui/controls/image.h"
#include "ui/ui_parts.h"

#include <cmath>

namespace pollen::apps {
  std::unique_ptr<Node> appIcon(const Application& app, float size, Renderer& renderer, IconContext context) {
    IconResolver::setThemeName(context.theme);
    static IconResolver resolver;
    const auto pixels = static_cast<int>(std::ceil(size * context.bufferScale));
    const auto resolved = resolver.resolveAppIcon({.appId = app.id, .desktopIcon = app.icon}, pixels);
    if (resolved.empty()) {
      return parts::icon("apps", size, ColorRole::OnSurfaceVariant);
    }
    auto image = ui::image({.fit = ImageFit::Contain, .width = size, .height = size});
    image->setAsyncReadyCallback(std::move(context.loaded));
    image->setSourceAppIcon(renderer, resolved, pixels);
    return image;
  }
} // namespace pollen::apps
