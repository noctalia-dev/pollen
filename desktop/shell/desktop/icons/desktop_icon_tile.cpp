#include "shell/desktop/icons/desktop_icon_tile.h"

#include "icons/icon_resolver.h"
#include "render/animation/animation_manager.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/style.h"
#include "wayland/surface.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace desktop_icon {

  float iconSize(DesktopIconSize size) {
    switch (size) {
    case DesktopIconSize::Small:
      return 32.0F;
    case DesktopIconSize::Medium:
      return 48.0F;
    case DesktopIconSize::Large:
      return 64.0F;
    }
    std::unreachable();
  }

  // Shrink the incoming miniatures into their slots. The tile itself stays still for hit testing.
  void animatePreview(AnimationManager& animations, const Tile& tile, std::size_t existing) {
    auto* cover = tile.artwork;
    const auto enter = [cover, existing](float t) {
      cover->setScale(0.82F + 0.18F * t);
      const auto& icons = cover->children();
      for (std::size_t i = existing; i < icons.size(); ++i) {
        auto& icon = *icons[i];
        icon.setTranslate(0, -icon.height() * (1 - t));
        icon.setScale(1.0F + (1 - t) * 0.8F);
        icon.setOpacity(std::clamp(t * 2, 0.0F, 1.0F));
      }
    };
    enter(0);
    animations.animateSpring({}, 1, kLayoutSpring, enter, {}, cover);
  }

  void GroupMotion::play(AnimationManager& animations, const Tile& tile, const std::filesystem::path& path) const {
    if (path == cover) {
      // A short squash and rebound also acknowledges additions beyond the four visible miniatures.
      const auto bounce = [box = tile.artwork](float t) {
        const float pulse = std::sin(t * 2 * std::numbers::pi_v<float>) * (1 - t);
        box->setScale(1 + 0.14F * pulse, 1 - 0.14F * pulse);
      };
      animations.animate(0, 1, Style::animNormal, Easing::Linear, bounce, {}, tile.artwork);
    } else if (std::ranges::contains(released, path)) {
      const float dx = x - tile.box->x() - tile.box->width() / 2;
      const float dy = y - tile.box->y() - tile.box->height() / 2;
      const auto settle = [box = tile.box, dx, dy](float t) {
        box->setTranslate(dx * (1 - t), dy * (1 - t) - 48 * t * (1 - t));
        box->setScale(0.65F + 0.35F * t);
      };
      settle(0);
      animations.animateSpring({}, 1, kLayoutSpring, settle, {}, tile.box);
    }
  }

  std::string resolveIcon(IconResolver& resolver, const DesktopFile& file, int pixels) {
    for (const auto& name : file.icons) {
      const auto& path = resolver.resolve(name, pixels);
      if (!path.empty()) {
        return path;
      }
    }
    return resolver.resolve(file.directory ? "folder" : "text-x-generic", pixels);
  }

  void Tile::updatePreview(Renderer& renderer) const {
    if (preview && !source->empty() && preview->sourcePath().empty()) {
      preview->setSourceFile(renderer, *source, {.targetSize = static_cast<int>(preview->width())});
      if (preview->hasImage()) {
        artwork->setVisible(false);
      }
    }
  }

  bool Tile::contains(float x, float y) const {
    // The input region stays at the destination cell while its artwork moves.
    return x >= box->x() && y >= box->y() && x < box->x() + box->width() && y < box->y() + box->height();
  }

  std::optional<DesktopIconCell> TileLayer::hit(float x, float y, const DesktopIconLayout::Selection* skip) const {
    // The full name can extend into another cell. Drag targets always use the fixed grid.
    if (!skip && fullName && fullName->containsScenePoint(x, y)) {
      return selection;
    }
    for (const auto& tile : tiles) {
      if ((!skip || !skip->contains(tile.cell)) && tile.contains(x, y)) {
        return tile.cell;
      }
    }
    return std::nullopt;
  }

  void TileLayer::updateInputRegion(Surface& surface) const {
    std::vector<InputRect> regions;
    const auto include = [&](const Box& box) {
      regions.push_back(InputRect::fromLayout({box.x(), box.y(), box.width(), box.height()}));
    };
    for (const auto& tile : tiles) {
      include(*tile.box);
    }
    if (fullName) {
      include(*fullName);
    }
    surface.setInputRegion(regions);
  }

  void TileLayer::showName(Node& scene, Renderer& renderer, std::optional<DesktopIconCell> cell, LayoutRect bounds) {
    if (fullName) {
      scene.removeChild(fullName);
      fullName = nullptr;
      compactName->setVisible(true);
      compactName = nullptr;
    }
    selection = cell;
    if (!cell) {
      return;
    }
    const auto tile = std::ranges::find(tiles, *cell, &Tile::cell);
    if (tile == tiles.end()) {
      return;
    }

    const auto& icon = *tile->box;
    const auto& compact = *tile->label;
    auto label = ui::label({
        .text = compact.text(),
        .font = compact.font(),
        .maxWidth = compact.maxWidth(),
        .maxLines = 0,
        .textAlign = TextAlign::Center,
    });
    label->layout(renderer);
    if (label->height() <= compact.height()) {
      return;
    }

    // Keep the grid fixed. At the bottom edge put the name above the artwork instead.
    const float top = icon.y() + compact.y() - Style::spaceXs;
    const float height = label->height() + 2 * Style::spaceXs;
    const float bottom = bounds.y + bounds.height;
    const bool above = top + height > bottom && icon.y() - height >= bounds.y;
    const float y = above ? icon.y() - height : std::max(bounds.y, std::min(top, bottom - height));
    auto background = ui::box({
        .out = &fullName,
        .styleRadius = Style::radiusLg,
        .width = icon.width(),
        .height = std::max(height, icon.y() + icon.height() - y),
    });
    compactName = tile->label;
    compactName->setVisible(false);
    background->setPosition(icon.x(), y);
    // At the bottom the selected tile paints over the extension, keeping its artwork in place.
    background->setZIndex(above ? 0 : 1);
    label->setPosition((icon.width() - label->width()) / 2, Style::spaceXs);
    const ItemPart parts[] = {{label.get()}};
    applyItemState(*background, {.chosen = true}, parts);
    background->addChild(std::move(label));
    scene.addChild(std::move(background));
  }

  void Tile::paint(ItemState state) const {
    // The wallpaper has no panel surface behind the hover tint.
    const bool active = state.hovered || state.chosen;
    const ItemPart parts[] = {{glyph}, {label}};
    applyItemState(
        *box, state, parts,
        {.restFill = active && !panel ? colorSpecFromRole(ColorRole::SurfaceContainer) : clearColorSpec()}
    );
    if (panel || active) {
      label->clearShadow();
    } else {
      label->setShadow(colorSpecFromRole(ColorRole::Surface, 0.85F), 0.0F, 1.0F);
    }
  }

  static Box* insertTarget(Node& parent, bool enabled, float width, float height) {
    if (!enabled) {
      return nullptr;
    }
    Box* target = nullptr;
    parent.addChild(
        ui::box({.out = &target, .styleRadius = Style::radiusLg, .width = width, .height = height, .opacity = 0.0F})
    );
    applyItemState(*target, {.dropTarget = true});
    return target;
  }

  Tile fileTile(
      Node& parent, DesktopIconCell cell, const DesktopFile& file, const std::string& icon, float size, float width,
      float height, bool insertHint, Renderer& renderer, DesktopPreviews::Source source, bool panel
  ) {
    auto* target = insertTarget(parent, insertHint, width, height);
    auto tile = ui::box({.styleRadius = Style::radiusLg, .width = width, .height = height});

    auto artwork = ui::node({.width = width, .height = height});
    auto fallback = ui::glyph({.glyph = file.directory ? "folder" : "file", .glyphSize = size});
    fallback->layout(renderer);
    fallback->setPosition((width - fallback->width()) / 2, Style::spaceXs);
    if (!icon.empty()) {
      auto image = ui::image({.width = size, .height = size});
      image->setPosition((width - size) / 2, Style::spaceXs);
      image->setSourceFile(renderer, icon, {.targetSize = static_cast<int>(size)});
      fallback->setVisible(image->loadState() == ImageLoadState::Failed);
      image->setAsyncReadyCallback([source = image.get(), glyph = fallback.get()] {
        glyph->setVisible(source->loadState() == ImageLoadState::Failed);
      });
      artwork->addChild(std::move(image));
    }

    auto label = ui::label({
        .text = file.name,
        .font = TextFont{.size = Style::fontSizeCaption},
        .color = colorSpecFromRole(ColorRole::OnSurface),
        .maxWidth = width - Style::spaceMd,
        .maxLines = panel || file.isLauncher() ? 2 : 1,
        .textAlign = TextAlign::Center,
        .ellipsize = panel || file.isLauncher() ? TextEllipsize::End : TextEllipsize::Middle,
    });
    label->layout(renderer);
    label->setPosition((width - label->width()) / 2, size + Style::spaceSm + Style::spaceXs / 2);
    Tile view{cell, tile.get(), target, fallback.get(), label.get(), artwork.get()};
    view.panel = panel;
    artwork->addChild(std::move(fallback));
    tile->addChild(std::move(artwork));
    if (source) {
      auto preview = ui::image({.out = &view.preview, .styleRadius = Style::radiusSm, .width = size, .height = size});
      preview->setPosition((width - size) / 2, Style::spaceXs);
      preview->setAsyncReadyCallback([image = preview.get(), iconGroup = view.artwork] {
        iconGroup->setVisible(!image->hasImage());
      });
      view.source = std::move(source);
      view.updatePreview(renderer);
      tile->addChild(std::move(preview));
    }
    if (file.symlink) {
      const auto diameter = std::clamp(size * 0.4F, 16.0F, 24.0F);
      auto badge = ui::column(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = colorSpecFromRole(ColorRole::Primary),
           .styleRadius = diameter / 2,
           .border = colorSpecFromRole(ColorRole::Surface),
           .width = diameter,
           .height = diameter},
          ui::glyph(
              {.glyph = "arrow-up-right",
               .glyphSize = diameter * 0.78F,
               .color = colorSpecFromRole(ColorRole::OnPrimary)}
          )
      );
      badge->layout(renderer);
      badge->setPosition((width - size) / 2 - Style::spaceXs / 2, Style::spaceXs + size - diameter);
      tile->addChild(std::move(badge));
    }
    tile->addChild(std::move(label));
    parent.addChild(std::move(tile));
    view.paint({});
    return view;
  }
  Tile groupTile(
      Node& parent, DesktopIconCell cell, const DesktopIconGroup& group, std::span<const DesktopFile> files,
      IconResolver& icons, float size, float width, float height, bool insertHint, Renderer& renderer
  ) {
    auto* target = insertTarget(parent, insertHint, width, height);
    auto tile = ui::box({.styleRadius = Style::radiusLg, .width = width, .height = height});
    auto cover = ui::box(
        {.fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
         .border = colorSpecFromRole(ColorRole::OutlineVariant),
         .styleRadius = Style::radiusXl,
         .width = size,
         .height = size}
    );
    cover->setPosition((width - size) / 2, Style::spaceXs);
    const float gap = size / 12;
    const float side = (size - gap * 3) / 2;
    for (std::size_t i = 0; i < std::min<std::size_t>(4, group.members.size()); ++i) {
      const auto it = std::ranges::find(files, group.members[i], &DesktopFile::path);
      if (it == files.end()) {
        continue;
      }
      const float x = i == 2 && group.members.size() == 3 ? (size - side) / 2 : gap + (i % 2 == 0 ? 0 : side + gap);
      const float y = group.members.size() == 2 ? (size - side) / 2 : gap + (i < 2 ? 0 : side + gap);
      auto icon = it->preview && !it->preview->path.empty() ? it->preview->path
                                                            : resolveIcon(icons, *it, static_cast<int>(size));
      if (!icon.empty()) {
        auto image = ui::image({.styleRadius = Style::radiusSm, .width = side, .height = side});
        image->setPosition(x, y);
        image->setSourceFile(renderer, icon, {.targetSize = static_cast<int>(size)});
        cover->addChild(std::move(image));
      } else {
        auto glyph = ui::glyph({.glyph = it->directory ? "folder" : "file", .glyphSize = side});
        glyph->setPosition(x, y);
        cover->addChild(std::move(glyph));
      }
    }
    auto label = ui::label(
        {.text = group.name,
         .font = TextFont{.size = Style::fontSizeCaption},
         .maxWidth = width - Style::spaceMd,
         .maxLines = 1,
         .textAlign = TextAlign::Center,
         .ellipsize = TextEllipsize::End}
    );
    label->layout(renderer);
    label->setPosition((width - label->width()) / 2, size + Style::spaceSm + Style::spaceXs / 2);
    Tile view{cell, tile.get(), target, nullptr, label.get(), cover.get()};
    tile->addChild(std::move(cover));
    tile->addChild(std::move(label));
    parent.addChild(std::move(tile));
    view.paint({});
    return view;
  }
} // namespace desktop_icon
