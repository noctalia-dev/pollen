#pragma once

#include "render/core/renderer.h"
#include "render/text/cairo_glyph_renderer.h"
#include "render/text/cairo_text_renderer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

class GlSharedContext;
class Node;
class RenderBackend;
class RenderTarget;
enum class RenderGraphicsResetStatus;
struct Mat3;

struct RenderFrameResult {
  bool presented = false;
  bool needsFollowUpFrame = false;
};

class RenderContext {
public:
  RenderContext();
  ~RenderContext();

  RenderContext(const RenderContext&) = delete;
  RenderContext& operator=(const RenderContext&) = delete;

  void initialize(GlSharedContext& shared);
  void cleanup();
  void prepareForGraphicsReset();
  void restoreAfterGraphicsReset(GlSharedContext& shared);
  void finishGraphicsResetRecovery() noexcept { m_graphicsResetPending = false; }

  // overlay renders after sceneRoot in surface coordinates, for content that must cover the whole scene.
  RenderFrameResult renderScene(RenderTarget& target, Node* sceneRoot, Node* overlay = nullptr);
  // Capture a non-interactive copy before a layout replaces the visible nodes. The target must be current.
  std::unique_ptr<Node> snapshot(const RenderTarget& target, const Node& root);
  void setDamageTrackingEnabled(bool enabled) noexcept { m_damageTrackingEnabled = enabled; }
  bool damageTrackingEnabled() const noexcept { return m_damageTrackingEnabled; }
  void setDamageVisualizerEnabled(bool enabled) noexcept { m_damageVisualizerEnabled = enabled; }
  bool damageVisualizerEnabled() const noexcept { return m_damageVisualizerEnabled; }
  // Returns false if the surface could not be made current (e.g. teardown);
  // best-effort callers may ignore it, render paths must skip the frame.
  bool makeCurrent(RenderTarget& target);
  bool setTextFontFamily(std::string_view family, std::string_view monospace = {});
  const text::FontFamilies& fontFamilies() const noexcept { return m_textRenderer.fontFamilies(); }
  // Default multiplier for every text size, for targets without their own (RenderTarget::setTextScale).
  // Clamped by clampTextScale(). Bumps the text metrics generation.
  void setTextScale(float scale);
  float textScale() const noexcept { return m_textScale; }
  // Clamps a text scale to [0.5, 3]; non-finite values become 1.
  static float clampTextScale(float scale) noexcept;
  void setTextBaseDirection(bool rtl);

  // Request that uploaded text- and icon-glyph textures be dropped and
  // re-rasterized. The drop is deferred to the next renderScene so it runs with
  // the context current. Used to recover from GPU memory loss across
  // suspend/resume.
  void invalidateGlyphTexturesNextFrame() noexcept { m_glyphTexturesDirty = true; }
  void invalidateGpuResourcesNextFrame() noexcept;

  RenderBackend& backend() noexcept { return *m_backend; }
  const RenderBackend& backend() const noexcept { return *m_backend; }

  // Texture/text-generation access for ScaledRenderer views and graphics-lifecycle owners.
  TextureManager& textureManager();
  void setAsyncTextureCache(AsyncTextureCache* cache) noexcept { m_asyncTextureCache = cache; }
  AsyncTextureCache* asyncTextureCache() const noexcept { return m_asyncTextureCache; }
  // Changes whenever cached text measurements stop being valid, registerFontFile() included.
  std::uint64_t textMetricsGeneration() const noexcept;

private:
  friend class ScaledRenderer;

  bool makeCurrentNoSurface();
  void handleGraphicsReset(RenderGraphicsResetStatus status);

  std::unique_ptr<RenderBackend> m_backend;
  CairoTextRenderer m_textRenderer;
  CairoGlyphRenderer m_glyphRenderer;
  float m_textScale = 1.0F;
  // Text scale of the target being drawn; valid only during renderScene.
  float m_frameTextScale = 1.0F;
  bool m_textBaseDirRtl = false;
  std::uint64_t m_textMetricsGeneration = 1;
  std::uint64_t m_gpuResourceGeneration = 0;
  bool m_glyphTexturesDirty = false;
  bool m_graphicsResetPending = false;
  bool m_damageTrackingEnabled = true;
  bool m_damageVisualizerEnabled = false;
  GlSharedContext* m_shared = nullptr;
  AsyncTextureCache* m_asyncTextureCache = nullptr;
};
