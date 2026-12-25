#include "shell/wallpaper/panel/wallpaper_mosaic.h"

#include "cursor-shape-v1-client-protocol.h"
#include "render/animation/motion_service.h"
#include "render/backend/render_backend.h"
#include "render/codecs/thumbnail_service.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "shell/render/programs/wallpaper_mosaic_program.h"
#include "shell/wallpaper/panel/wallpaper_scanner.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/style.h"
#include "util/file_utils.h"

#include <algorithm>
#include <cmath>
#include <utility>

WallpaperMosaic::WallpaperMosaic(
    ScrollView& scroll, ThumbnailService* thumbnails, const std::vector<WallpaperEntry>& entries, float scale,
    std::function<void()> changed, std::function<void(std::size_t)> activate
)
    : m_scroll(scroll), m_scale(scale), m_thumbnails(thumbnails), m_entries(entries), m_changed(std::move(changed)),
      m_activate(std::move(activate)), m_checkSize((Style::baseGlyphSize + 2 * Style::spaceXs) * scale) {
  m_scroll.setScrollSpringDuration(Style::animSlow + Style::animNormal);
  m_scroll.setOnScrollChanged([this](float) {
    m_pressed.reset();
    markLayoutDirty();
    markPaintDirty();
  });
  addChild(
      ui::column(
          {.out = &m_check,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = colorSpecFromRole(ColorRole::Primary),
           .radius = m_checkSize / 2,
           .width = m_checkSize,
           .height = m_checkSize,
           .visible = false},
          ui::glyph(
              {.glyph = "check",
               .glyphSize = Style::baseGlyphSize * scale,
               .color = colorSpecFromRole(ColorRole::OnPrimary)}
          )
      )
  );
  const auto motion = [this](const InputArea::PointerData& p) {
    const auto index = hit(p.localX, p.localY);
    m_input->setCursorShape(index ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    // Ignore synthesized motion when the keyboard scrolls a new row under the pointer.
    const float y = p.localY - m_scroll.scrollOffset();
    if (m_keyboard && p.localX == m_pointerX && std::abs(y - m_pointerY) < 0.5F) {
      return;
    }
    m_keyboard = false;
    m_pointerX = p.localX;
    m_pointerY = y;
    if (index) {
      highlight(*index);
    }
  };
  addChild(
      ui::inputArea(
          {.out = &m_input,
           .zIndex = 1,
           .onEnter = motion,
           .onLeave = [this] { m_pointerX = m_pointerY = -1; },
           .onMotion = motion,
           .onPress =
               [this](const InputArea::PointerData& p) {
                 if (p.pressed) {
                   m_pressed = hit(p.localX, p.localY);
                 }
                 markPaintDirty();
               },
           .onClick =
               [this](const InputArea::PointerData& p) {
                 if (auto index = hit(p.localX, p.localY); index && index == m_pressed) {
                   m_activate(*index);
                 }
               },
           .onAxisHandler =
               [this](const InputArea::PointerData&) {
                 m_keyboard = false;
                 return false;
               }}
      )
  );
}

void WallpaperMosaic::reset(std::string_view current, bool filtering) {
  m_filtering = filtering && animationManager() && MotionService::instance().enabled();
  m_current = current;
  m_index = 0;
  if (!current.empty()) {
    const auto it = std::ranges::find_if(m_entries, [&](const auto& entry) {
      return !entry.isDir && FileUtils::normalizeWallpaperPath(entry.absPath.string()) == current;
    });
    if (it != m_entries.end()) {
      m_index = static_cast<std::size_t>(it - m_entries.begin());
    }
  }
  m_rebuild = true;
  m_pressed.reset();
  m_keyboard = true;
  markLayoutDirty();
  m_changed();
}

bool WallpaperMosaic::move(int dx, int dy) {
  if (m_rebuild) {
    return false;
  }
  if (const auto next = m_layout.neighbor(m_index, dx, dy)) {
    m_keyboard = true;
    highlight(*next);
    reveal();
    return true;
  }
  return false;
}

void WallpaperMosaic::reveal() {
  const float y = m_layout.cell(m_index).y;
  const float margin = m_layout.pitch * wallpaper::mosaic::verticalMargin;
  const auto offset = m_scroll.scrollTarget();
  if (y - margin < offset) {
    m_scroll.scrollBy(y - margin - offset);
  } else if (y + margin > offset + m_viewport) {
    m_scroll.scrollBy(y + margin - m_viewport - offset);
  }
}

void WallpaperMosaic::highlight(std::size_t index) {
  if (m_index == index || index >= m_entries.size() || m_rebuild) {
    return;
  }
  const auto previous = std::exchange(m_index, index);
  animateEmphasis(previous);
  animateEmphasis(index);
  m_changed();
}

void WallpaperMosaic::animateEmphasis(std::size_t index) {
  auto* animations = animationManager();
  if (!animations) {
    m_emphasis.clear();
    m_emphasis[m_index].amount = 1.0F;
    markPaintDirty();
    return;
  }
  auto& entry = m_emphasis[index];
  const float target = index == m_index ? 1.0F : 0.0F;
  if (entry.spring) {
    if (animations->retargetSpring(entry.spring, target)) {
      return;
    }
    // A previous completion may still be queued for this entry.
    animations->cancel(entry.spring);
  }
  entry.spring = animations->animate(
      entry.amount, target, Style::animSlow + Style::animNormal, Easing::CriticallyDampedSpring,
      [this, index](float amount) {
        m_emphasis.at(index).amount = std::clamp(amount, 0.0F, 1.0F);
        markPaintDirty();
      },
      [this, index] {
        if (index != m_index) {
          m_emphasis.erase(index);
        } else {
          m_emphasis.at(index).spring = 0;
        }
      },
      this
  );
}

void WallpaperMosaic::resize(Renderer& renderer, float width, float height) {
  if (width <= 0 || height <= 0) {
    return;
  }
  const bool resized = m_rebuild || m_layout.width != width || m_viewport != height;
  if (resized) {
    if (animationManager()) {
      animationManager()->cancelForOwner(this);
    }
    if (m_filtering) {
      saveFrames();
    } else {
      releaseFrames();
    }
    m_viewport = height;
    m_layout = wallpaper::mosaic::arrange(width, height, m_entries.size(), m_scale);
    setSize(width, m_layout.height);
    m_input->setFrameSize(width, m_layout.height);
    const auto focus = m_entries.empty() ? wallpaper::mosaic::Cell{} : m_layout.cell(m_index);
    m_emphasis.clear();
    if (!m_entries.empty()) {
      m_emphasis[m_index].amount = 1.0F;
    }
    m_scroll.requestScrollToOffset(m_index == 0 ? 0 : focus.y - height / 2);
    m_scroll.setMinScrollWheelStep(m_layout.pitch * 0.35F);
  }
  m_scroll.setSize(width, height);
  m_scroll.layout(renderer);
  const auto [first, end] = m_layout.visible(m_scroll.scrollOffset(), height);
  const int target =
      std::clamp(static_cast<int>(std::ceil(1.7F * m_layout.pitch * renderer.renderScale() / 128)) * 128, 192, 1280);
  if (resized || first != m_first || end != m_end || target != m_targetPx) {
    if (!resized && m_resultsProgress >= 1) {
      releaseFrames();
    }
    bindVisible(first, end, target);
    m_rebuild = false;
    if (std::exchange(m_filtering, false)) {
      animateResults();
    }
  }
  for (const auto& tile : m_tiles) {
    if (tile.placeholder->visible()) {
      tile.placeholder->layout(renderer);
    }
  }
  if (m_check->visible()) {
    m_check->layout(renderer);
  }
}

WallpaperMosaic::~WallpaperMosaic() {
  releaseFrames();
  for (const auto& tile : m_tiles) {
    if (!tile.path.empty()) {
      m_thumbnails->release(tile.path, m_targetPx);
    }
  }
}

// Preserve only visible photos, including their interpolated positions if
// a second keystroke arrives before the first reflow has finished.
void WallpaperMosaic::saveFrames() {
  decltype(m_previous) frames;
  const float offset = m_scroll.scrollOffset();
  m_previousGlow = glow();
  m_previousGlow.center.y -= offset;
  for (auto i = m_first; i < m_end; ++i) {
    auto& tile = m_tiles[i - m_first];
    if (tile.path.empty()) {
      continue;
    }
    auto pose = frame(i);
    pose.center.y -= offset;
    const auto extent = pose.pitch * wallpaper::mosaic::halfHeight;
    if (pose.center.y + extent < 0 || pose.center.y - extent > m_viewport) {
      continue;
    }
    const auto amount = emphasis(i);
    // A second keystroke can arrive before a larger thumbnail is ready.
    // Keep using the image already on screen until its replacement arrives.
    if (!tile.texture.valid()) {
      auto old = m_previous.find(tile.path);
      if (old != m_previous.end() && old->second.texture.valid()) {
        auto& previous = old->second;
        previous.frame = pose;
        previous.emphasis = amount;
        previous.matched = false;
        frames.insert(m_previous.extract(old));
        continue;
      }
    }
    // Transfer this binding to the transition. bindVisible acquires its own
    // reference, possibly at a different resolution for a smaller result set.
    if (frames.try_emplace(tile.path, Previous{pose, tile.texture, m_targetPx, amount}).second) {
      tile.path.clear();
    }
  }
  // Keep at most one window of departing thumbnails. Backspacing through
  // an empty result set can then reuse photos without decoding them again.
  for (auto it = m_previous.begin(); it != m_previous.end() && frames.size() < m_tiles.size();) {
    auto& previous = it->second;
    if (previous.matched || frames.contains(it->first)) {
      ++it;
      continue;
    }
    previous.frame.opacity *= 1.0F - m_resultsProgress;
    previous.frame.pitch *= 1.0F - 0.10F * m_resultsProgress;
    previous.frame.center.y += m_resultsOffset - offset;
    previous.emphasis *= 1.0F - m_resultsProgress;
    frames.insert(m_previous.extract(it++));
  }
  releaseFrames();
  m_previous = std::move(frames);
}

void WallpaperMosaic::releaseFrames() {
  for (const auto& [path, previous] : m_previous) {
    m_thumbnails->release(path, previous.targetPx);
  }
  m_previous.clear();
  m_resultsProgress = 1;
}

void WallpaperMosaic::animateResults() {
  for (const auto& tile : m_tiles) {
    if (auto old = m_previous.find(tile.path); old != m_previous.end()) {
      old->second.matched = true;
    }
  }
  m_resultsOffset = m_scroll.scrollOffset();
  m_resultsProgress = 0;
  animationManager()->animate(
      0, 1, Style::animNormal + Style::animFast, Easing::EaseInOutQuad,
      [this](float value) {
        m_resultsProgress = value;
        positionTiles();
      },
      {}, this
  );
  positionTiles();
}

WallpaperMosaic::Frame WallpaperMosaic::frame(std::size_t index) const {
  Frame target{m_layout.cell(index), m_layout.pitch};
  if (m_resultsProgress >= 1 || index < m_first || index >= m_end) {
    return target;
  }
  const auto& tile = m_tiles[index - m_first];
  if (const auto old = m_previous.find(tile.path); old != m_previous.end() && old->second.frame.opacity > 0) {
    auto start = old->second.frame;
    start.center.y += m_resultsOffset;
    return start.towards(target, m_resultsProgress);
  }
  target.opacity = m_resultsProgress;
  target.pitch *= std::lerp(0.90F, 1.0F, m_resultsProgress);
  return target;
}

void WallpaperMosaic::bindVisible(std::size_t first, std::size_t end, int target) {
  // Acquire before releasing the previous window so overlapping textures stay resident.
  while (m_tiles.size() < end - first) {
    auto& tile = m_tiles.emplace_back();
    addChild(
        ui::column(
            {.out = &tile.placeholder,
             .align = FlexAlign::Center,
             .justify = FlexJustify::Center,
             .gap = Style::spaceSm * m_scale,
             .visible = false},
            ui::glyph({.out = &tile.icon, .color = colorSpecFromRole(ColorRole::Primary)})
        )
    );
  }
  std::vector<std::string> previous;
  for (std::size_t i = 0; i < m_tiles.size(); ++i) {
    auto& tile = m_tiles[i];
    if (!tile.path.empty()) {
      previous.emplace_back(std::move(tile.path));
    }
    tile = {.placeholder = tile.placeholder, .icon = tile.icon, .folderName = tile.folderName};
    tile.placeholder->setVisible(false);
    if (first + i >= end) {
      continue;
    }
    const auto& entry = m_entries[first + i];
    tile.icon->setGlyph(entry.isDir ? "folder" : "photo");
    tile.icon->setGlyphSize(m_layout.pitch * 0.21F);
    if (entry.isDir && !tile.folderName) {
      tile.placeholder->addChild(
          ui::label(
              {.out = &tile.folderName,
               .font = {.size = Style::fontSizeBody * m_scale, .weight = FontWeight::Medium},
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .maxLines = 1,
               .textAlign = TextAlign::Center,
               .ellipsize = TextEllipsize::Middle,
               .baselineMode = LabelBaselineMode::TextFixedHeight}
          )
      );
    }
    if (tile.folderName) {
      tile.folderName->setVisible(entry.isDir);
      if (entry.isDir) {
        tile.folderName->setText(entry.name);
      }
    }
    if (m_thumbnails && !entry.isDir) {
      tile.path = entry.absPath.string();
      tile.current = FileUtils::normalizeWallpaperPath(tile.path) == m_current;
      tile.texture = m_thumbnails->acquire(tile.path, target);
    }
  }
  for (const auto& path : previous) {
    m_thumbnails->release(path, m_targetPx);
  }
  m_targetPx = target;
  m_first = first;
  m_end = end;
  positionTiles();
}

void WallpaperMosaic::refreshTextures(std::string_view current) {
  const bool changed = m_current != current;
  m_current = current;
  for (auto& tile : m_tiles) {
    if (changed && !tile.path.empty()) {
      tile.current = FileUtils::normalizeWallpaperPath(tile.path) == m_current;
    }
    if (!tile.path.empty() && !tile.texture.valid()) {
      tile.texture = m_thumbnails->peek(tile.path, m_targetPx);
    }
  }
  positionTiles();
}

void WallpaperMosaic::positionTiles() {
  m_check->setVisible(false);
  for (std::size_t i = 0; i < m_end - m_first; ++i) {
    const auto pose = frame(m_first + i);
    const auto& cell = pose.center;
    const auto& tile = m_tiles[i];
    const auto old = m_previous.find(tile.path);
    tile.placeholder->setVisible(!tile.texture.valid() && (old == m_previous.end() || !old->second.texture.valid()));
    if (tile.placeholder->visible()) {
      tile.placeholder->setOpacity(pose.opacity);
      const float size = m_layout.pitch * 0.76F;
      tile.placeholder->setSize(size, size);
      tile.placeholder->setPosition(cell.x - size / 2, cell.y - size / 2);
    }
    if (tile.current) {
      m_check->setOpacity(m_resultsProgress);
      m_check->setPosition(cell.x - m_checkSize / 2, cell.y + pose.pitch * 0.19F - m_checkSize / 2);
      m_check->setVisible(true);
    }
  }
  markPaintDirty();
}

std::optional<std::size_t> WallpaperMosaic::hit(float x, float y) const {
  for (std::size_t i = m_first; i < m_end; ++i) {
    const auto pose = frame(i);
    if (pose.opacity > 0.1F && pose.center.contains(x, y, pose.pitch)) {
      return i;
    }
  }
  return std::nullopt;
}

float WallpaperMosaic::emphasis(std::size_t index) const {
  const auto active = m_emphasis.find(index);
  const float amount = active == m_emphasis.end() ? 0.0F : active->second.amount;
  if (m_resultsProgress < 1) {
    const auto old = m_previous.find(m_tiles[index - m_first].path);
    if (old != m_previous.end()) {
      return std::lerp(old->second.emphasis, amount, m_resultsProgress);
    }
  }
  return amount;
}

WallpaperMosaic::Frame WallpaperMosaic::glow() const {
  // The glow travels between the actual selections without zooming any
  // unrelated photos that the pointer skipped.
  float x = 0;
  float y = 0;
  float total = 0;
  for (const auto& [index, highlight] : m_emphasis) {
    const auto cell = frame(index).center;
    x += cell.x * highlight.amount;
    y += cell.y * highlight.amount;
    total += highlight.amount;
  }
  auto from = m_previousGlow;
  from.center.y += m_resultsOffset;
  if (total <= 0) {
    return from;
  }
  Frame to{{x / total, y / total}, m_layout.pitch};
  return from.pitch > 0 && m_resultsProgress < 1 ? from.towards(to, m_resultsProgress) : to;
}

void WallpaperMosaic::draw(RenderBackend& backend, const CustomDrawContext& context) const {
  if (m_first == m_end && (m_previous.empty() || m_resultsProgress >= 1)) {
    return;
  }
  const auto light = glow();
  auto& program = backend.extension<WallpaperMosaicProgram>();
  program.begin(context, light.center.x, light.center.y, light.pitch, m_scroll.scrollOffset(), m_viewport);
  const auto hover = resolveColorSpec(interactionOverlay(colorSpecFromRole(ColorRole::OnSurface), Interaction::Hover));
  const auto press = resolveColorSpec(interactionOverlay(colorSpecFromRole(ColorRole::OnSurface), Interaction::Press));
  for (const auto& [path, previous] : m_previous) {
    if (previous.matched || m_resultsProgress >= 1 || previous.frame.opacity <= 0) {
      continue;
    }
    auto pose = previous.frame;
    pose.center.y += m_resultsOffset;
    pose.opacity *= 1.0F - m_resultsProgress;
    pose.pitch *= 1.0F - 0.10F * m_resultsProgress;
    const auto lift = previous.emphasis * (1.0F - m_resultsProgress);
    auto overlay = hover;
    overlay.a *= lift;
    program.draw(pose, lift, overlay, previous.texture);
  }
  const auto paint = [&](std::size_t i, float lift) {
    auto overlay = i == m_index && m_input->pressed() ? press : hover;
    overlay.a *= lift;
    const auto& tile = m_tiles[i - m_first];
    auto texture = tile.texture;
    if (!texture.valid()) {
      if (const auto old = m_previous.find(tile.path); old != m_previous.end()) {
        texture = old->second.texture;
      }
    }
    program.draw(frame(i), lift, overlay, texture);
  };
  // Paint the largest picture over the adjoining rims.
  std::size_t front = m_end;
  float highest = 0;
  for (std::size_t i = m_first; i < m_end; ++i) {
    const float lift = emphasis(i);
    if (lift > highest) {
      if (front < m_end) {
        paint(front, highest);
      }
      front = i;
      highest = lift;
    } else {
      paint(i, lift);
    }
  }
  if (front < m_end) {
    paint(front, highest);
  }
}
