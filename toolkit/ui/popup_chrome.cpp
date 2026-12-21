#include "ui/popup_chrome.h"

#include "render/scene/node.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"

#include <algorithm>
#include <cmath>

namespace popup_chrome {
  std::uint32_t extent(float value) noexcept { return static_cast<std::uint32_t>(std::max(1.0F, std::ceil(value))); }

  void setShadow(PopupSurface& surface, const ShadowStyle& shadow, float radius, float opacity) {
    const auto offset = shadowDirectionOffset(shadow.direction);
    surface.setShadow(radius, Style::popupShadowsEnabled() ? shadow.alpha * opacity : 0.0F, offset.x, offset.y);
  }

  Box* addCardBackground(Node& parent, float contentScale) {
    auto box = ui::box({});
    box->setCardStyle(contentScale, 1.0F, Style::popupBordersEnabled());
    box->setStyleRadius(Style::radiusLg, contentScale);
    box->setFrameSize(parent.width(), parent.height());
    return static_cast<Box*>(parent.addChild(std::move(box)));
  }

} // namespace popup_chrome
