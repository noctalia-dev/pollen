#include "shell/bar/widgets/dock/art.h"

#include "config/config_types.h"
#include "render/core/image_decoder.h"
#include "render/core/image_effects.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/bar/widgets/dock/icon_shadow.h"
#include "shell/bar/widgets/dock/model.h"
#include "ui/builders.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
  constexpr Color kMaskColor = rgba(1, 1, 1);

  std::shared_ptr<const ToplevelIconPixels> loadIcon(const ResolvedIcon& icon, int target) {
    auto loaded = loadImageFile(icon.path, target);
    if (!loaded) {
      return {};
    }
    if (icon.symbolic) {
      image_effects::symbolicMask(loaded->rgba, kMaskColor);
    }
    return std::make_shared<ToplevelIconPixels>(std::move(loaded->rgba), loaded->width, loaded->height);
  }

  void addShadow(Node& group, Renderer& renderer, const std::shared_ptr<const ToplevelIconPixels>& mask, float scale) {
    const float pad = shell::dock::kIconShadowPadding * scale;
    const float size = group.width() + 2 * pad;
    auto shadow = ui::image({.width = size, .height = size});
    if (shadow->setSourceAppIcon(renderer, {.pixels = mask}, mask->width)) {
      shadow->setForegroundTint(ColorSpec{.fixed = rgba(0, 0, 0, 0.55F)});
      shadow->setPosition(-pad, shell::dock::kIconShadowOffsetY * scale - pad);
      shadow->setHitTestVisible(false);
      group.addChild(std::move(shadow));
    }
  }
} // namespace

namespace shell::dock {
  Node* Art::add(
      Node& parent, Renderer& renderer, const Tile& tile, const DockModel& model, const DockWidgetOptions& options,
      const Config& config, float iconSize, bool shadow, ColorSpec tint, float edgeInset
  ) {
    auto group = ui::node({.width = iconSize, .height = iconSize});
    const auto* window = tile.members.size() == 1 ? &model.windows[tile.members.front()] : nullptr;
    const float peak = edgeInset < 0 ? 1.0F : options.magnificationScale;
    const float density = std::max(1.0F, renderer.renderScale());
    const int target = std::max(1, static_cast<int>(std::round(std::round(iconSize * density) * peak)));
    const auto resolved = m_resolver.resolveAppIcon(
        {
            .appId = tile.appId,
            // The model has already selected an exact entry. An absent icon must not trigger fuzzy matching.
            .desktopIcon = tile.entry ? std::string_view(tile.entry->icon) : std::string_view{},
            .windowIcon = window ? std::string_view(window->iconName) : std::string_view{},
            .windowPixels = window ? window->iconPixels : nullptr,
            .source = config.shell.appIconSource,
            .preferSymbolic = options.preferSymbolicIcons,
            .fallbackIcon = {},
        },
        target
    );

    const auto fallback = [&] {
      auto glyph = ui::glyph(
          {.glyph = "app-window", .glyphSize = iconSize, .color = tint, .width = iconSize, .height = iconSize}
      );
      glyph->measure(renderer);
      return group->addChild(std::move(glyph));
    };
    if (resolved.empty()) {
      fallback();
      return parent.addChild(std::move(group));
    }

    auto image = ui::image({.width = iconSize, .height = iconSize});
    if (resolved.icon.symbolic) {
      image->setForegroundTint(tint);
    } else {
      image->setAppIconColorization(effectiveShellAppIconColorizationTint(config.shell, options.colorizeIcons));
    }
    if (shadow && edgeInset > 0) {
      const float scale =
          std::min(1.0F, edgeInset / static_cast<float>(kIconShadowPadding + std::abs(kIconShadowOffsetY)));
      const int pad = std::max(1, static_cast<int>(std::round(scale * kIconShadowPadding * density * peak)));
      auto [it, inserted] =
          m_shadows.try_emplace(Key{resolved.icon.path, resolved.pixels, resolved.icon.symbolic, target, pad});
      auto& cached = it->second;
      cached.used = true;
      if (inserted) {
        // Share both pixel buffers across repeated favorites, groups and individual windows.
        cached.source = resolved.pixels ? resolved.pixels : loadIcon(resolved.icon, target);
        if (cached.source) {
          auto mask = makeIconShadow(*cached.source, target, pad);
          if (mask.valid()) {
            cached.mask = std::make_shared<ToplevelIconPixels>(std::move(mask));
          }
        }
      }
      if (cached.source) {
        image->setSourceAppIcon(renderer, {.pixels = cached.source}, target);
      }
      if (image->hasImage() && cached.mask) {
        addShadow(*group, renderer, cached.mask, scale);
      }
    } else if (resolved.pixels) {
      image->setSourceAppIcon(renderer, resolved, target);
    } else {
      image->setSourceFile(
          renderer, resolved.icon.path,
          {.targetSize = static_cast<int>(std::round(iconSize)),
           .oversample = peak,
           .mipmap = true,
           .symbolicColor = resolved.icon.symbolic ? std::optional{kMaskColor} : std::nullopt}
      );
    }
    if (image->loadState() == ImageLoadState::Loading) {
      auto* glyph = fallback();
      image->setAsyncReadyCallback([icon = image.get(), glyph] { glyph->setOpacity(icon->hasImage() ? 0.0F : 1.0F); });
    } else if (!image->hasImage()) {
      fallback();
      return parent.addChild(std::move(group));
    }
    group->addChild(std::move(image));
    return parent.addChild(std::move(group));
  }
} // namespace shell::dock
