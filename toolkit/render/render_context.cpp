#include "render/render_context.h"

#include "core/application_identity.h"
#include "core/files/resource_paths.h"
#include "core/log.h"
#include "core/scoped_timer.h"
#include "core/ui_phase.h"
#include "render/backend/render_backend.h"
#include "render/core/damage_region.h"
#include "render/core/texture_handle.h"
#include "render/core/texture_manager.h"
#include "render/gl_shared_context.h"
#include "render/render_target.h"
#include "render/scene/custom_draw_node.h"
#include "render/scene/glyph_node.h"
#include "render/scene/image_node.h"
#include "render/scene/node.h"
#include "render/scene/rect_node.h"
#include "render/scene/snapshot_node.h"
#include "render/scene/spinner_node.h"
#include "render/scene/text_node.h"
#include "util/sys_utils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("render");
  constexpr float kPaintCullSlack = 16.0F;
  constexpr auto kVisualizerFadeDuration = std::chrono::milliseconds(350);
  constexpr std::size_t kMaxVisualizerEntries = 32;

  struct DrawItem {
    const Node* node = nullptr;
    Mat3 worldTransform = Mat3::identity();
    float effectiveOpacity = 1.0F;
    BufferRect bufferBounds{};
    BufferRect clipRect{};
    bool hasClip = false;
  };

  BufferRect clipRectForLogical(
      float scaleX, float scaleY, std::uint32_t bw, std::uint32_t bh, float left, float top, float right, float bottom
  ) {
    const auto maxX = static_cast<std::int32_t>(bw);
    const auto maxY = static_cast<std::int32_t>(bh);
    // Round clip edges independently in buffer space so fractional origins do not drop the final column/row.
    const std::int32_t x0 = std::clamp(static_cast<std::int32_t>(std::floor(left * scaleX)), std::int32_t{0}, maxX);
    const std::int32_t x1 = std::clamp(static_cast<std::int32_t>(std::ceil(right * scaleX)), std::int32_t{0}, maxX);
    const std::int32_t y0 = std::clamp(static_cast<std::int32_t>(std::floor(top * scaleY)), std::int32_t{0}, maxY);
    const std::int32_t y1 = std::clamp(static_cast<std::int32_t>(std::ceil(bottom * scaleY)), std::int32_t{0}, maxY);
    return BufferRect{
        .x = x0,
        .y = y0,
        .width = std::max(std::int32_t{0}, x1 - x0),
        .height = std::max(std::int32_t{0}, y1 - y0),
    };
  }

  BufferRect transformLocalRectToBuffer(
      const Mat3& world, float left, float top, float right, float bottom, float scaleX, float scaleY, std::uint32_t bw,
      std::uint32_t bh
  ) {
    const Vec2 p0 = world.transformPoint(left, top);
    const Vec2 p1 = world.transformPoint(right, top);
    const Vec2 p2 = world.transformPoint(left, bottom);
    const Vec2 p3 = world.transformPoint(right, bottom);
    const float minX = std::min({p0.x, p1.x, p2.x, p3.x});
    const float maxX = std::max({p0.x, p1.x, p2.x, p3.x});
    const float minY = std::min({p0.y, p1.y, p2.y, p3.y});
    const float maxY = std::max({p0.y, p1.y, p2.y, p3.y});

    const auto maxW = static_cast<std::int32_t>(bw);
    const auto maxH = static_cast<std::int32_t>(bh);
    // 1-buffer-pixel safety margin absorbs unit-aligned pixel snapping and linear-filter sampling at edges.
    const std::int32_t x0 = std::clamp(static_cast<std::int32_t>(std::floor(minX * scaleX)) - 1, std::int32_t{0}, maxW);
    const std::int32_t y0 = std::clamp(static_cast<std::int32_t>(std::floor(minY * scaleY)) - 1, std::int32_t{0}, maxH);
    const std::int32_t x1 = std::clamp(static_cast<std::int32_t>(std::ceil(maxX * scaleX)) + 1, std::int32_t{0}, maxW);
    const std::int32_t y1 = std::clamp(static_cast<std::int32_t>(std::ceil(maxY * scaleY)) + 1, std::int32_t{0}, maxH);
    return BufferRect{
        .x = x0,
        .y = y0,
        .width = std::max(std::int32_t{0}, x1 - x0),
        .height = std::max(std::int32_t{0}, y1 - y0),
    };
  }

  std::uint64_t combineProxyInstanceKey(std::uint64_t proxyKey, std::uint64_t nodeId) noexcept {
    std::uint64_t h = proxyKey ^ (nodeId * 0x9E3779B97F4A7C15ULL);
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBULL;
    h ^= h >> 31;
    // Set high bit so proxy instance keys never collide with plain sequential nodeIds.
    return h | (std::uint64_t{1} << 63);
  }

  Mat3 nodeLocalTransform(const Node* node) {
    const float cx = node->transformOriginX();
    const float cy = node->transformOriginY();
    return Mat3::translation(node->x() + node->translateX(), node->y() + node->translateY())
        * Mat3::translation(cx, cy)
        * Mat3::rotation(node->rotation())
        * Mat3::scale(node->scaleX(), node->scaleY())
        * Mat3::translation(-cx, -cy);
  }

  void collectSceneItems(
      CairoTextRenderer& textRenderer, CairoGlyphRenderer& glyphRenderer, float renderScale, float frameTextScale,
      const Node* node, const Mat3& parentTransform, float parentOpacity, float scaleX, float scaleY, std::uint32_t bw,
      std::uint32_t bh, float clipLeft, float clipTop, float clipRight, float clipBottom, bool hasClip,
      bool ignoreNodeOpacity, bool parentPaintContained, std::uint64_t proxyKey, std::vector<DrawItem>& outItems,
      std::vector<PaintSnapshotEntry>* outSnapshot
  ) {
    if (!node->visible()) {
      return;
    }

    const Mat3 worldTransform = parentTransform * nodeLocalTransform(node);
    const float effectiveOpacity = ignoreNodeOpacity ? parentOpacity : parentOpacity * node->opacity();
    float boundsLeft = 0.0F;
    float boundsTop = 0.0F;
    float boundsRight = 0.0F;
    float boundsBottom = 0.0F;
    Node::transformedBounds(node, worldTransform, boundsLeft, boundsTop, boundsRight, boundsBottom);

    const bool paintContained = parentPaintContained || node->paintContained();
    if (paintContained
        && hasClip
        && node->type() != NodeType::RenderProxy
        && node->width() > 0.0F
        && node->height() > 0.0F
        && (boundsRight + kPaintCullSlack <= clipLeft
            || boundsLeft - kPaintCullSlack >= clipRight
            || boundsBottom + kPaintCullSlack <= clipTop
            || boundsTop - kPaintCullSlack >= clipBottom)) {
      return;
    }

    const BufferRect fullSurface{
        .x = 0,
        .y = 0,
        .width = static_cast<std::int32_t>(bw),
        .height = static_cast<std::int32_t>(bh),
    };
    const BufferRect clipRect =
        hasClip ? clipRectForLogical(scaleX, scaleY, bw, bh, clipLeft, clipTop, clipRight, clipBottom) : fullSurface;

    auto emitEntry = [&](BufferRect bufferBounds) {
      bufferBounds = bufferBounds.intersect(clipRect);
      if (bufferBounds.empty()) {
        return;
      }
      outItems.push_back(
          DrawItem{
              .node = node,
              .worldTransform = worldTransform,
              .effectiveOpacity = effectiveOpacity,
              .bufferBounds = bufferBounds,
              .clipRect = clipRect,
              .hasClip = hasClip,
          }
      );
      if (!outSnapshot) {
        return;
      }
      outSnapshot->push_back(
          PaintSnapshotEntry{
              .instanceKey = proxyKey == 0 ? node->nodeId() : combineProxyInstanceKey(proxyKey, node->nodeId()),
              .paintVersion = node->paintVersion(),
              .bufferBounds = bufferBounds,
              .clipRect = clipRect,
              .worldTransform = worldTransform,
              .nodeWidth = node->width(),
              .nodeHeight = node->height(),
              .effectiveOpacity = effectiveOpacity,
              .hasClip = hasClip,
          }
      );
    };

    switch (node->type()) {
    case NodeType::Rect: {
      if (node->width() > 0.0F && node->height() > 0.0F) {
        const auto* rect = static_cast<const RectNode*>(node);
        const auto& style = rect->style();
        const float px = std::max(1e-4F, std::hypot(scaleX * worldTransform.m[0], scaleY * worldTransform.m[1]));
        const float py = std::max(1e-4F, std::hypot(scaleX * worldTransform.m[3], scaleY * worldTransform.m[4]));
        const float minDevScale = std::min(px, py);
        const float aaSlack = minDevScale < 1.0F ? std::min(2.0F / minDevScale, 32.0F) : 2.0F;
        const float borderW = std::max(0.0F, style.borderWidth);
        const float maxBorderW = borderW > 0.0F ? borderW + 1.0F / minDevScale : 0.0F;
        const float pad = std::max(maxBorderW + std::max(0.0F, style.softness) + aaSlack, aaSlack);
        emitEntry(transformLocalRectToBuffer(
            worldTransform, -pad, -pad, node->width() + pad, node->height() + pad, scaleX, scaleY, bw, bh
        ));
      }
      break;
    }
    case NodeType::Text: {
      const auto* text = static_cast<const TextNode*>(node);
      if (!text->text().empty()) {
        const auto m = textRenderer.measure(
            renderScale, text->text(), text->fontSize() * frameTextScale, text->font(), text->maxWidth(),
            text->maxLines(), text->textAlign(), text->ellipsize(), text->useMarkup()
        );
        float l = std::min({0.0F, m.left, m.inkLeft});
        float r = std::max({m.width, m.right, m.inkRight});
        float t = std::min(m.top, m.inkTop);
        float b = std::max(m.bottom, m.inkBottom);
        if (text->hasShadow()) {
          l = std::min(l, l + text->shadowOffsetX());
          r = std::max(r, r + text->shadowOffsetX());
          t = std::min(t, t + text->shadowOffsetY());
          b = std::max(b, b + text->shadowOffsetY());
        }
        emitEntry(transformLocalRectToBuffer(worldTransform, l, t, r, b, scaleX, scaleY, bw, bh));
      }
      break;
    }
    case NodeType::Image: {
      const auto* img = static_cast<const ImageNode*>(node);
      if (img->textureId() != 0 && node->width() > 0.0F && node->height() > 0.0F) {
        const float pad = std::max(0.0F, img->borderWidth()) + 2.0F;
        emitEntry(transformLocalRectToBuffer(
            worldTransform, -pad, -pad, node->width() + pad, node->height() + pad, scaleX, scaleY, bw, bh
        ));
      }
      break;
    }
    case NodeType::Glyph: {
      const auto* icon = static_cast<const GlyphNode*>(node);
      if (icon->codepoint() != 0) {
        const auto m = glyphRenderer.measureGlyph(renderScale, icon->codepoint(), icon->fontSize());
        float l = std::min(0.0F, m.left);
        float r = std::max(m.width, m.right);
        float t = m.top;
        float b = m.bottom;
        if (icon->hasShadow()) {
          l = std::min(l, l + icon->shadowOffsetX());
          r = std::max(r, r + icon->shadowOffsetX());
          t = std::min(t, t + icon->shadowOffsetY());
          b = std::max(b, b + icon->shadowOffsetY());
        }
        emitEntry(transformLocalRectToBuffer(worldTransform, l, t, r, b, scaleX, scaleY, bw, bh));
      }
      break;
    }
    case NodeType::Spinner: {
      if (node->width() > 0.0F && node->height() > 0.0F) {
        emitEntry(transformLocalRectToBuffer(
            worldTransform, -2.0F, -2.0F, node->width() + 2.0F, node->height() + 2.0F, scaleX, scaleY, bw, bh
        ));
      }
      break;
    }
    case NodeType::RenderProxy: {
      const auto* proxy = static_cast<const RenderProxyNode*>(node);
      const Node* source = proxy->source();
      bool sourceContainsProxy = false;
      for (const Node* current = node; current != nullptr; current = current->parent()) {
        if (current == source) {
          sourceContainsProxy = true;
          break;
        }
      }
      if (source != nullptr && !sourceContainsProxy) {
        const Mat3 sourceParent = worldTransform
            * Mat3::translation(-(source->x() + source->translateX()), -(source->y() + source->translateY()));
        const std::uint64_t nextProxyKey =
            proxyKey == 0 ? proxy->nodeId() : combineProxyInstanceKey(proxyKey, proxy->nodeId());
        collectSceneItems(
            textRenderer, glyphRenderer, renderScale, frameTextScale, source, sourceParent, effectiveOpacity, scaleX,
            scaleY, bw, bh, clipLeft, clipTop, clipRight, clipBottom, hasClip, true, false, nextProxyKey, outItems,
            outSnapshot
        );
      }
      return;
    }
    case NodeType::CustomDraw: {
      const auto* custom = static_cast<const CustomDrawNode*>(node);
      LayoutRect localBounds{};
      if (custom->paintBounds(localBounds)) {
        if (localBounds.width > 0.0F && localBounds.height > 0.0F) {
          emitEntry(transformLocalRectToBuffer(
              worldTransform, localBounds.x - 2.0F, localBounds.y - 2.0F, localBounds.x + localBounds.width + 2.0F,
              localBounds.y + localBounds.height + 2.0F, scaleX, scaleY, bw, bh
          ));
        }
      } else {
        emitEntry(clipRect);
      }
      break;
    }
    case NodeType::Base:
      break;
    }

    const auto& children = node->children();
    bool childrenSorted = true;
    for (std::size_t i = 1; i < children.size(); ++i) {
      if (children[i]->zIndex() < children[i - 1]->zIndex()) {
        childrenSorted = false;
        break;
      }
    }

    std::vector<const Node*> orderedChildren;
    if (!childrenSorted) {
      orderedChildren.reserve(children.size());
      for (const auto& child : children) {
        orderedChildren.push_back(child.get());
      }
      std::ranges::stable_sort(orderedChildren, [](const Node* a, const Node* b) { return a->zIndex() < b->zIndex(); });
    }

    float childClipLeft = clipLeft;
    float childClipTop = clipTop;
    float childClipRight = clipRight;
    float childClipBottom = clipBottom;
    bool childHasClip = hasClip;

    if (node->clipChildren()) {
      childClipLeft = hasClip ? std::max(childClipLeft, boundsLeft) : boundsLeft;
      childClipTop = hasClip ? std::max(childClipTop, boundsTop) : boundsTop;
      childClipRight = hasClip ? std::min(childClipRight, boundsRight) : boundsRight;
      childClipBottom = hasClip ? std::min(childClipBottom, boundsBottom) : boundsBottom;
      childHasClip = true;
    }

    if (childHasClip && (childClipRight <= childClipLeft || childClipBottom <= childClipTop)) {
      return;
    }

    if (childrenSorted) {
      for (const auto& child : children) {
        collectSceneItems(
            textRenderer, glyphRenderer, renderScale, frameTextScale, child.get(), worldTransform, effectiveOpacity,
            scaleX, scaleY, bw, bh, childClipLeft, childClipTop, childClipRight, childClipBottom, childHasClip, false,
            paintContained, proxyKey, outItems, outSnapshot
        );
      }
    } else {
      for (const auto* child : orderedChildren) {
        collectSceneItems(
            textRenderer, glyphRenderer, renderScale, frameTextScale, child, worldTransform, effectiveOpacity, scaleX,
            scaleY, bw, bh, childClipLeft, childClipTop, childClipRight, childClipBottom, childHasClip, false,
            paintContained, proxyKey, outItems, outSnapshot
        );
      }
    }
  }

  void drawCollectedItem(
      RenderBackend& backend, CairoTextRenderer& textRenderer, CairoGlyphRenderer& glyphRenderer, float renderScale,
      float frameTextScale, float sw, float sh, const DrawItem& item
  ) {
    const Node* node = item.node;
    const Mat3& worldTransform = item.worldTransform;
    const float effectiveOpacity = item.effectiveOpacity;

    switch (node->type()) {
    case NodeType::Rect: {
      const auto* rect = static_cast<const RectNode*>(node);
      auto style = rect->style();
      style.fill.a *= effectiveOpacity;
      style.border.a *= effectiveOpacity;
      for (auto& stop : style.gradientStops) {
        stop.color.a *= effectiveOpacity;
      }
      backend.drawRect(sw, sh, node->width(), node->height(), style, worldTransform);
      break;
    }
    case NodeType::Text: {
      const auto* text = static_cast<const TextNode*>(node);
      if (!text->text().empty()) {
        const TextFont& font = text->font();
        if (text->hasShadow()) {
          auto shadowColor = text->shadowColor();
          shadowColor.a *= effectiveOpacity;
          const Mat3 shadowTransform = worldTransform * Mat3::translation(text->shadowOffsetX(), text->shadowOffsetY());
          textRenderer.draw(
              renderScale, sw, sh, 0.0F, 0.0F, text->text(), text->fontSize() * frameTextScale, shadowColor,
              shadowTransform, font, text->maxWidth(), text->maxLines(), text->textAlign(), text->ellipsize(),
              text->useMarkup(), {renderScale, renderScale}
          );
        }
        auto color = text->color();
        color.a *= effectiveOpacity;
        textRenderer.draw(
            renderScale, sw, sh, 0.0F, 0.0F, text->text(), text->fontSize() * frameTextScale, color, worldTransform,
            font, text->maxWidth(), text->maxLines(), text->textAlign(), text->ellipsize(), text->useMarkup(),
            {renderScale, renderScale}
        );
      }
      break;
    }
    case NodeType::Image: {
      const auto* img = static_cast<const ImageNode*>(node);
      if (img->textureId() != 0) {
        backend.drawImage(
            RenderImageDraw{
                .texture = img->textureId(),
                .surfaceWidth = sw,
                .surfaceHeight = sh,
                .width = node->width(),
                .height = node->height(),
                .tint = img->tint(),
                .saturation = img->saturation(),
                .monochromeTint = img->monochromeTint(),
                .alphaMaskTint = img->alphaMaskTint(),
                .opacity = effectiveOpacity,
                .radius = img->radius(),
                .borderColor = img->borderColor(),
                .borderWidth = img->borderWidth(),
                .fitMode = static_cast<RenderImageFitMode>(img->fitMode()),
                .textureWidth = static_cast<float>(img->textureWidth()),
                .textureHeight = static_cast<float>(img->textureHeight()),
                .transform = worldTransform,
                .scrim = img->scrim(),
            }
        );
      }
      break;
    }
    case NodeType::Glyph: {
      const auto* icon = static_cast<const GlyphNode*>(node);
      if (icon->codepoint() != 0) {
        if (icon->hasShadow()) {
          auto shadowColor = icon->shadowColor();
          shadowColor.a *= effectiveOpacity;
          const Mat3 shadowTransform = worldTransform * Mat3::translation(icon->shadowOffsetX(), icon->shadowOffsetY());
          glyphRenderer.drawGlyph(
              renderScale, sw, sh, 0.0F, 0.0F, icon->codepoint(), icon->fontSize(), shadowColor, shadowTransform
          );
        }
        auto color = icon->color();
        color.a *= effectiveOpacity;
        glyphRenderer.drawGlyph(
            renderScale, sw, sh, 0.0F, 0.0F, icon->codepoint(), icon->fontSize(), color, worldTransform
        );
      }
      break;
    }
    case NodeType::Spinner: {
      const auto* spinner = static_cast<const SpinnerNode*>(node);
      auto style = spinner->style();
      style.color.a *= effectiveOpacity;
      backend.drawSpinner(sw, sh, node->width(), node->height(), style, worldTransform);
      break;
    }
    case NodeType::CustomDraw:
      static_cast<const CustomDrawNode*>(node)->draw(
          backend,
          CustomDrawContext{
              .surfaceWidth = sw,
              .surfaceHeight = sh,
              .pixelScaleX = renderScale > 0.0F ? renderScale : 1.0F,
              .pixelScaleY = renderScale > 0.0F ? renderScale : 1.0F,
              .transform = worldTransform,
              .opacity = effectiveOpacity,
              .width = node->width(),
              .height = node->height(),
          }
      );
      break;
    case NodeType::RenderProxy:
    case NodeType::Base:
      break;
    }
  }

  void drawFullScene(
      RenderBackend& backend, CairoTextRenderer& text, CairoGlyphRenderer& glyphs, float scale, float textScale,
      std::uint32_t width, std::uint32_t height, const std::vector<DrawItem>& items
  ) {
    backend.disableScissor();
    backend.clear(rgba(0.0F, 0.0F, 0.0F, 0.0F));
    const float sw = static_cast<float>(width) / scale;
    const float sh = static_cast<float>(height) / scale;
    for (const DrawItem& item : items) {
      if (item.hasClip) {
        backend.setScissor(item.clipRect.toGlScissor(height));
      } else {
        backend.disableScissor();
      }
      drawCollectedItem(backend, text, glyphs, scale, textScale, sw, sh, item);
    }
  }

  void drawDamageVisualizerOverlay(
      RenderBackend& backend, const std::vector<DamageVisualizerEntry>& entries,
      std::chrono::steady_clock::time_point now, float sw, float sh, float safeScale, std::uint32_t bh
  ) {
    if (entries.empty()) {
      return;
    }
    const float invScale = 1.0F / safeScale;
    backend.setBlendMode(RenderBlendMode::PremultipliedAlpha);
    for (const auto& entry : entries) {
      if (entry.rect.empty()) {
        continue;
      }
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - entry.createdAt);
      const float ratio =
          1.0F - static_cast<float>(elapsed.count()) / static_cast<float>(kVisualizerFadeDuration.count());
      const float alpha = std::clamp(ratio, 0.0F, 1.0F);
      if (alpha <= 0.0F) {
        continue;
      }
      const RoundedRectStyle style{
          .fill = rgba(1.0F, 0.15F, 0.35F, 0.22F * alpha),
          .border = rgba(1.0F, 0.15F, 0.35F, 0.85F * alpha),
          .borderWidth = 2.0F,
      };
      backend.setScissor(entry.rect.toGlScissor(bh));
      backend.drawRect(
          sw, sh, static_cast<float>(entry.rect.width) * invScale, static_cast<float>(entry.rect.height) * invScale,
          style,
          Mat3::translation(static_cast<float>(entry.rect.x) * invScale, static_cast<float>(entry.rect.y) * invScale)
      );
    }
    backend.disableScissor();
  }

} // namespace

RenderContext::RenderContext() = default;

RenderContext::~RenderContext() { cleanup(); }

void RenderContext::initialize(GlSharedContext& shared) {
  cleanup();
  m_shared = &shared;
  m_backend = createDefaultRenderBackend();
  m_backend->initialize(shared);

  // Pango handles font fallback via Fontconfig automatically; no explicit chain.
  m_backend->textureManager().probeExtensions();
  m_textRenderer.initialize(m_backend.get(), &m_backend->textureManager());
  m_glyphRenderer.initialize(
      paths::libraryAssetPath("fonts/pollen-tabler.ttf").string(), m_backend.get(), &m_backend->textureManager()
  );
  m_textRenderer.setFontFamily(m_textFontFamily);
  m_textRenderer.setBaseDirection(m_textBaseDirRtl);
  ++m_textMetricsGeneration;
  m_graphicsResetPending = false;
  m_damageTrackingEnabled = !SysUtils::isEnvFlagOff(applicationEnvVar("DAMAGE_TRACKING").c_str());
  m_damageVisualizerEnabled = SysUtils::isEnvFlagOn(applicationEnvVar("DAMAGE_VISUALIZER").c_str());
  if (!m_damageTrackingEnabled || m_damageVisualizerEnabled) {
    kLog.info("damage tracking: enabled={} visualizer={}", m_damageTrackingEnabled, m_damageVisualizerEnabled);
  }
}

void RenderContext::restoreAfterGraphicsReset(GlSharedContext& shared) {
  if (m_backend == nullptr) {
    throw std::runtime_error("cannot restore an uninitialized render context");
  }
  m_shared = &shared;
  m_backend->initialize(shared);
  m_backend->textureManager().probeExtensions();
  invalidateGpuResourcesNextFrame();
}

void RenderContext::prepareForGraphicsReset() {
  if (m_backend == nullptr) {
    return;
  }

  m_textRenderer.abandonGlyphTextures();
  m_glyphRenderer.abandonGlyphTextures();
  m_backend->abandonAfterGraphicsReset();
}

bool RenderContext::makeCurrentNoSurface() {
  if (m_backend == nullptr || m_graphicsResetPending) {
    return false;
  }
  return m_backend->makeCurrentNoSurface();
}

bool RenderContext::makeCurrent(RenderTarget& target) {
  return m_backend != nullptr && !m_graphicsResetPending && m_backend->makeCurrent(target);
}

void RenderContext::setTextFontFamily(std::string family) {
  if (family.empty()) {
    family = "sans-serif";
  }
  if (m_textFontFamily == family) {
    return;
  }
  makeCurrentNoSurface();
  m_textFontFamily = std::move(family);
  m_textRenderer.setFontFamily(m_textFontFamily);
  ++m_textMetricsGeneration;
}

float RenderContext::clampTextScale(float scale) noexcept {
  return std::isfinite(scale) ? std::clamp(scale, 0.5F, 3.0F) : 1.0F;
}

void RenderContext::setTextScale(float scale) {
  scale = clampTextScale(scale);
  if (m_textScale == scale) {
    return;
  }
  m_textScale = scale;
  ++m_textMetricsGeneration;
}

void RenderContext::setTextBaseDirection(bool rtl) {
  if (m_textBaseDirRtl == rtl) {
    return;
  }
  makeCurrentNoSurface();
  m_textBaseDirRtl = rtl;
  m_textRenderer.setBaseDirection(rtl);
  ++m_textMetricsGeneration;
}

void RenderContext::notifyFontConfigChanged() {
  m_textRenderer.notifyFontConfigChanged();
  ++m_textMetricsGeneration;
}

std::unique_ptr<Node> RenderContext::snapshot(const RenderTarget& target, const Node& root) {
  const float scale = target.contentScale();
  if (!m_backend
      || m_graphicsResetPending
      || m_glyphTexturesDirty
      || scale <= 0
      || root.width() <= 0
      || root.height() <= 0) {
    return {};
  }
  const auto width = static_cast<std::uint32_t>(std::ceil(root.width() * scale));
  const auto height = static_cast<std::uint32_t>(std::ceil(root.height() * scale));
  auto buffer = m_backend->createFramebuffer(width, height);
  if (!buffer) {
    return {};
  }
  const float textScale = target.textScale().value_or(m_textScale);
  std::vector<DrawItem> items;
  collectSceneItems(
      m_textRenderer, m_glyphRenderer, scale, textScale, &root, Mat3::translation(-root.x(), -root.y()), 1.0F, scale,
      scale, width, height, 0, 0, root.width(), root.height(), true, true, false, 0, items, nullptr
  );
  {
    UiPhaseScope renderPhase(UiPhase::Render);
    m_backend->bindFramebuffer(*buffer);
    m_backend->setViewport(width, height);
    m_backend->setBlendMode(RenderBlendMode::PremultipliedAlpha);
    drawFullScene(*m_backend, m_textRenderer, m_glyphRenderer, scale, textScale, width, height, items);
    m_backend->bindDefaultFramebuffer();
    m_backend->setViewport(target.bufferWidth(), target.bufferHeight());
    m_backend->disableScissor();
  }
  return std::make_unique<SnapshotNode>(std::move(buffer), scale);
}

RenderFrameResult RenderContext::renderScene(RenderTarget& target, Node* sceneRoot, Node* overlay) {
  if (m_backend == nullptr || m_graphicsResetPending) {
    return {};
  }
  const auto totalStart = std::chrono::steady_clock::now();
  const float renderScale = target.contentScale();
  const float safeScale = renderScale > 0.0F ? renderScale : 1.0F;
  m_frameTextScale = target.textScale().value_or(m_textScale);

  auto& damageState = target.damageState();
  std::uint32_t bw = target.bufferWidth();
  std::uint32_t bh = target.bufferHeight();
  if (bw == 0 || bh == 0) {
    return {};
  }

  bool needsGpuInvalidation = m_glyphTexturesDirty;
  for (Node* root : {sceneRoot, overlay}) {
    if (root != nullptr && m_gpuResourceGeneration != 0 && root->gpuResourceGeneration() != m_gpuResourceGeneration) {
      needsGpuInvalidation = true;
    }
  }

  bool forceFullDamage = !m_damageTrackingEnabled
      || needsGpuInvalidation
      || damageState.needsFullDamage(bw, bh, safeScale, m_frameTextScale, m_textMetricsGeneration);

  auto& visEntries = damageState.visualizerEntries();
  std::erase_if(visEntries, [totalStart](const DamageVisualizerEntry& entry) {
    return totalStart - entry.createdAt >= kVisualizerFadeDuration;
  });
  const bool hasVisualizerCleanup =
      !damageState.prevVisualizerRegion().empty() || (m_damageVisualizerEnabled && !visEntries.empty());

  std::vector<DrawItem> drawItems;
  std::vector<PaintSnapshotEntry> currSnapshot;
  auto collectAtSize = [&](std::uint32_t width, std::uint32_t height) {
    drawItems.clear();
    currSnapshot.clear();
    const float sw = static_cast<float>(width) / safeScale;
    const float sh = static_cast<float>(height) / safeScale;
    for (const Node* root : {sceneRoot, overlay}) {
      if (root != nullptr) {
        collectSceneItems(
            m_textRenderer, m_glyphRenderer, renderScale, m_frameTextScale, root, Mat3::identity(), 1.0F, safeScale,
            safeScale, width, height, 0.0F, 0.0F, sw, sh, false, false, false, 0, drawItems, &currSnapshot
        );
      }
    }
    std::ranges::sort(currSnapshot, [](const PaintSnapshotEntry& a, const PaintSnapshotEntry& b) {
      return a.instanceKey < b.instanceKey;
    });
  };

  collectAtSize(bw, bh);

  DamageRegion surfaceDamage;
  if (forceFullDamage) {
    surfaceDamage.setFull(bw, bh);
  } else {
    surfaceDamage = diffPaintSnapshots(damageState.prevSnapshot(), currSnapshot, bw, bh);
  }

  if (!forceFullDamage && surfaceDamage.empty() && !hasVisualizerCleanup) {
    return RenderFrameResult{.presented = false, .needsFollowUpFrame = false};
  }

  FrameBeginInfo beginInfo{};
  if (!m_backend->beginFrame(target, &beginInfo)) {
    damageState.invalidateAll();
    return {};
  }

  if (beginInfo.drawableWidth != bw || beginInfo.drawableHeight != bh) {
    bw = beginInfo.drawableWidth;
    bh = beginInfo.drawableHeight;
    forceFullDamage = true;
    damageState.invalidateAll();
    collectAtSize(bw, bh);
    surfaceDamage.setFull(bw, bh);
  }

  for (Node* root : {sceneRoot, overlay}) {
    if (root != nullptr && m_gpuResourceGeneration != 0 && root->gpuResourceGeneration() != m_gpuResourceGeneration) {
      root->invalidateGpuResources(target.renderer(), m_gpuResourceGeneration);
    }
  }

  if (m_glyphTexturesDirty) {
    m_textRenderer.invalidateGlyphTextures();
    m_glyphRenderer.invalidateGlyphTextures();
    m_glyphTexturesDirty = false;
  }

  DamageRegion paintDamage;
  if (forceFullDamage) {
    paintDamage.setFull(bw, bh);
  } else {
    paintDamage = damageState.computePaintDamage(surfaceDamage, beginInfo.bufferAge, bw, bh);
  }

  if (m_damageVisualizerEnabled) {
    const DamageRegion sceneSurfaceDamage = surfaceDamage;
    for (const BufferRect& rect : sceneSurfaceDamage.rects()) {
      const auto existing =
          std::ranges::find_if(visEntries, [&rect](const DamageVisualizerEntry& entry) { return entry.rect == rect; });
      if (existing != visEntries.end()) {
        existing->createdAt = totalStart;
      } else {
        visEntries.push_back(DamageVisualizerEntry{.rect = rect, .createdAt = totalStart});
      }
    }
    if (visEntries.size() > kMaxVisualizerEntries) {
      visEntries.erase(
          visEntries.begin(),
          visEntries.begin() + static_cast<std::ptrdiff_t>(visEntries.size() - kMaxVisualizerEntries)
      );
    }

    DamageRegion currVisRegion;
    for (const auto& entry : visEntries) {
      currVisRegion.add(entry.rect, bw, bh);
    }
    surfaceDamage.unite(damageState.prevVisualizerRegion(), bw, bh);
    surfaceDamage.unite(currVisRegion, bw, bh);
    paintDamage.unite(damageState.prevVisualizerRegion(), bw, bh);
    paintDamage.unite(currVisRegion, bw, bh);
    paintDamage.promoteToFullIfDense(bw, bh);
    damageState.prevVisualizerRegion() = currVisRegion;
  } else if (!damageState.prevVisualizerRegion().empty()) {
    surfaceDamage.unite(damageState.prevVisualizerRegion(), bw, bh);
    paintDamage.unite(damageState.prevVisualizerRegion(), bw, bh);
    paintDamage.promoteToFullIfDense(bw, bh);
    damageState.prevVisualizerRegion().clear();
    visEntries.clear();
  }

  const float sw = static_cast<float>(bw) / safeScale;
  const float sh = static_cast<float>(bh) / safeScale;
  const auto drawStart = std::chrono::steady_clock::now();
  {
    UiPhaseScope renderPhase(UiPhase::Render);
    if (paintDamage.isFull(bw, bh)) {
      drawFullScene(*m_backend, m_textRenderer, m_glyphRenderer, safeScale, m_frameTextScale, bw, bh, drawItems);
    } else {
      std::vector<RenderScissor> paintScissors;
      paintDamage.appendGlScissors(bh, paintScissors);
      m_backend->setDamageRegion(target, paintScissors);
      for (const BufferRect& dmgRect : paintDamage.rects()) {
        m_backend->setScissor(dmgRect.toGlScissor(bh));
        m_backend->clear(rgba(0.0F, 0.0F, 0.0F, 0.0F));
        for (const DrawItem& item : drawItems) {
          if (!item.bufferBounds.intersects(dmgRect)) {
            continue;
          }
          const BufferRect effectiveClip = item.hasClip ? item.clipRect.intersect(dmgRect) : dmgRect;
          if (effectiveClip.empty()) {
            continue;
          }
          m_backend->setScissor(effectiveClip.toGlScissor(bh));
          drawCollectedItem(*m_backend, m_textRenderer, m_glyphRenderer, renderScale, m_frameTextScale, sw, sh, item);
        }
      }
    }

    if (m_damageVisualizerEnabled && !visEntries.empty()) {
      drawDamageVisualizerOverlay(*m_backend, visEntries, totalStart, sw, sh, safeScale, bh);
    }
  }
  float ms = elapsedSince(drawStart);
  logSlowOperation(
      kLog, ms, "scene draw took {:.1F}ms ({}x{} logical, {}x{} buffer)", ms, target.logicalWidth(),
      target.logicalHeight(), bw, bh
  );

  std::vector<RenderScissor> swapDamage;
  if (!surfaceDamage.isFull(bw, bh)) {
    surfaceDamage.appendGlScissors(bh, swapDamage);
  }
  const bool presented = m_backend->endFrame(target, swapDamage);
  if (presented) {
    damageState.recordPresentedFrame(
        surfaceDamage, std::move(currSnapshot), bw, bh, safeScale, m_frameTextScale, m_textMetricsGeneration
    );
  } else {
    damageState.invalidateAll();
  }

  const RenderGraphicsResetStatus resetStatus = m_backend->graphicsResetStatus();
  ms = elapsedSince(totalStart);
  logSlowOperation(kLog, ms, "renderScene took {:.1F}ms total", ms);
  if (resetStatus != RenderGraphicsResetStatus::NoError) {
    damageState.invalidateAll();
    handleGraphicsReset(resetStatus);
  }

  const bool needsFollowUp =
      presented && ((m_damageVisualizerEnabled && !visEntries.empty()) || !damageState.prevVisualizerRegion().empty());
  return RenderFrameResult{.presented = presented, .needsFollowUpFrame = needsFollowUp};
}

TextMetrics RenderContext::measureTextScaled(
    float scale, std::string_view text, float fontSize, const TextFont& font, float maxWidth, int maxLines,
    TextAlign align, TextEllipsize ellipsize, bool useMarkup
) {
  auto m = m_textRenderer.measure(scale, text, fontSize, font, maxWidth, maxLines, align, ellipsize, useMarkup);
  return TextMetrics{
      .width = m.width,
      .left = m.left,
      .right = m.right,
      .top = m.top,
      .bottom = m.bottom,
      .inkTop = m.inkTop,
      .inkBottom = m.inkBottom,
      .inkLeft = m.inkLeft,
      .inkRight = m.inkRight,
      .lineCount = m.lineCount,
      .alignOffsetX = m.alignOffsetX
  };
}

TextMetrics RenderContext::measureFontScaled(float scale, float fontSize, const TextFont& font) {
  auto m = m_textRenderer.measureFont(scale, fontSize, font);
  return TextMetrics{
      .width = m.width,
      .left = m.left,
      .right = m.right,
      .top = m.top,
      .bottom = m.bottom,
      .inkTop = m.inkTop,
      .inkBottom = m.inkBottom,
      .inkLeft = m.inkLeft,
      .inkRight = m.inkRight,
      .capHeight = m.capHeight
  };
}

void RenderContext::measureTextCursorStopsScaled(
    float scale, std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets,
    std::vector<float>& outStops, const TextFont& font
) {
  m_textRenderer.measureCursorStops(scale, text, fontSize, byteOffsets, outStops, font);
}

void RenderContext::measureTextCursorStopsWrappedScaled(
    float scale, std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets, float maxWidth,
    std::vector<TextCursorStop>& outStops, const TextFont& font
) {
  m_textRenderer.measureCursorStopsWrapped(scale, text, fontSize, byteOffsets, maxWidth, outStops, font);
}

std::unique_ptr<TextSelectionLayout> RenderContext::makeTextSelectionLayoutScaled(
    float scale, std::string_view text, float fontSize, const TextFont& font, float maxWidth, int maxLines,
    TextAlign align, TextEllipsize ellipsize, bool markup
) {
  return m_textRenderer.makeTextSelectionLayout(
      scale, text, fontSize, font, maxWidth, maxLines, align, ellipsize, markup
  );
}

void RenderContext::measureTextCharSpansScaled(
    float scale, std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets,
    std::vector<TextCharSpan>& outSpans, const TextFont& font
) {
  m_textRenderer.measureCharSpans(scale, text, fontSize, byteOffsets, outSpans, font);
}

TextMetrics RenderContext::measureGlyphScaled(float scale, char32_t codepoint, float fontSize) {
  auto m = m_glyphRenderer.measureGlyph(scale, codepoint, fontSize);
  return TextMetrics{
      .width = m.width,
      .left = m.left,
      .right = m.right,
      .top = m.top,
      .bottom = m.bottom,
      .inkTop = m.top,
      .inkBottom = m.bottom,
      .inkLeft = m.left,
      .inkRight = m.right
  };
}

TextureManager& RenderContext::textureManager() {
  makeCurrentNoSurface();
  return m_backend->textureManager();
}

void RenderContext::invalidateGpuResourcesNextFrame() noexcept {
  ++m_gpuResourceGeneration;
  m_glyphTexturesDirty = true;
}

void RenderContext::handleGraphicsReset(RenderGraphicsResetStatus status) {
  if (m_graphicsResetPending) {
    return;
  }
  m_graphicsResetPending = true;
  m_shared->reportGraphicsReset(status, "render");
}

void RenderContext::cleanup() {
  if (m_backend != nullptr) {
    // Need a current context to destroy GL resources, but we may not have a surface.
    m_backend->makeCurrentNoSurface();
  }

  // Text renderers first: they destroy GL textures and need a current context.
  m_textRenderer.cleanup();
  m_glyphRenderer.cleanup();

  if (m_backend != nullptr) {
    m_backend->cleanup();
    m_backend.reset();
  }
}
