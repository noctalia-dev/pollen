#include "shell/desktop/desktop_widgets_host.h"

#include "config/config_service.h"
#include "core/log.h"
#include "render/core/shared_texture_cache.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "render/scene/node.h"
#include "scripting/plugin_id.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/wallpaper/wallpaper_geometry.h"
#include "shell/wayland/layer_surface.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace {

  constexpr Logger kLog("desktop");

  // Per-widget layer-shell namespace so compositor rules can target individual widgets.
  // The id already carries the "desktop-widget-" prefix; strip it to avoid doubling.
  std::string desktopWidgetNamespace(const DesktopWidgetState& state) {
    constexpr std::string_view kIdPrefix = "desktop-widget-";
    std::string_view uid = state.id;
    if (uid.starts_with(kIdPrefix)) {
      uid.remove_prefix(kIdPrefix.size());
    }
    return "pollen-desktop-widget-" + state.type + "-" + std::string(uid);
  }

} // namespace

DesktopWidgetsHost::~DesktopWidgetsHost() = default;

void DesktopWidgetsHost::initialize(const DesktopWidgetServices& services) {
  m_wayland = &services.wayland;
  m_config = services.config;
  m_renderContext = services.renderContext;
  m_textureCache = services.textureCache;
  m_factory = std::make_unique<DesktopWidgetFactory>(services.runtime);
}

void DesktopWidgetsHost::setWallpaperMasks(const OutputWallpaperMaskMap& masks) {
  for (auto it = m_wallpaperMasks.begin(); it != m_wallpaperMasks.end();) {
    const auto desired = masks.find(it->first);
    if (desired != masks.end() && desired->second == it->second.descriptor) {
      ++it;
      continue;
    }
    it = m_wallpaperMasks.erase(it);
  }

  if (m_textureCache != nullptr) {
    RenderBackend* backend = m_renderContext != nullptr ? &m_renderContext->backend() : nullptr;
    for (const auto& [outputName, descriptor] : masks) {
      if (m_wallpaperMasks.contains(outputName)) {
        continue;
      }
      const auto onChange = [this, name = outputName] { onWallpaperMaskTextureChanged(name); };
      const TextureCoverage coverage = wallpaperMaskCoverage(outputName);
      m_wallpaperMasks.emplace(
          outputName,
          LoadedWallpaperMask{
              .descriptor = descriptor,
              .mask = m_textureCache->acquire(
                  SharedTextureRequest{
                      .path = descriptor.path, .kind = SharedTextureKind::AlphaMask, .coverage = coverage
                  },
                  backend, onChange
              ),
              .wallpaper = m_textureCache->acquire(
                  SharedTextureRequest{
                      .path = descriptor.wallpaperPath, .kind = SharedTextureKind::Color, .coverage = coverage
                  },
                  backend, onChange
              ),
          }
      );
      validateWallpaperMask(outputName);
    }
  }
  for (auto& instance : m_instances) {
    updateWallpaperMask(*instance);
  }
}

TextureCoverage DesktopWidgetsHost::wallpaperMaskCoverage(const std::string& outputName) const {
  if (m_wayland == nullptr || m_config == nullptr) {
    return {};
  }
  const WaylandOutput* output = desktop_widgets::findOutputByKey(*m_wayland, outputName);
  if (output == nullptr) {
    return {};
  }
  return wallpaperTextureCoverage(m_wayland->outputs(), output->name, m_config->config().wallpaper.fillMode);
}

void DesktopWidgetsHost::refreshWallpaperMasks() {
  for (auto& [outputName, loaded] : m_wallpaperMasks) {
    const TextureCoverage coverage = wallpaperMaskCoverage(outputName);
    loaded.mask.setCoverage(coverage);
    loaded.wallpaper.setCoverage(coverage);
  }
  for (auto& instance : m_instances) {
    updateWallpaperMask(*instance);
  }
}

void DesktopWidgetsHost::validateWallpaperMask(const std::string& outputName) {
  const auto it = m_wallpaperMasks.find(outputName);
  if (it == m_wallpaperMasks.end() || it->second.validated) {
    return;
  }

  LoadedWallpaperMask& loaded = it->second;
  if (!loaded.mask.empty() && !loaded.wallpaper.empty() && !loaded.mask.failed() && !loaded.wallpaper.failed()) {
    const TextureHandle maskTexture = loaded.mask.texture();
    const TextureHandle wallpaperTexture = loaded.wallpaper.texture();
    if (!maskTexture.valid() || !wallpaperTexture.valid()) {
      return;
    }
    if (maskTexture.sourceWidth == wallpaperTexture.sourceWidth
        && maskTexture.sourceHeight == wallpaperTexture.sourceHeight) {
      loaded.validated = true;
      loaded.wallpaper.reset();
      return;
    }
  }

  kLog.warn("rejected wallpaper mask with invalid source dimensions for {}", outputName);
  m_wallpaperMasks.erase(it);
}

void DesktopWidgetsHost::onWallpaperMaskTextureChanged(const std::string& outputName) {
  validateWallpaperMask(outputName);
  for (auto& instance : m_instances) {
    if (instance->effectiveOutputName == outputName) {
      updateWallpaperMask(*instance);
    }
  }
}

void DesktopWidgetsHost::show(const DesktopWidgetProfile& profile) {
  const auto& widgets = profile.widgets;
  std::erase_if(m_instances, [this, &widgets](const auto& instance) {
    const auto index = instance->widgetIndex;
    if (index >= widgets.size()) {
      return true;
    }
    const auto& before = m_profile.widgets[index];
    const auto& after = widgets[index];
    return before.id != after.id || before.type != after.type || before.settings != after.settings;
  });
  m_profile = profile;
  syncInstances();
  refreshWallpaperMasks();
}

void DesktopWidgetsHost::hide() {
  m_instances.clear();
  m_profile = {};
}

void DesktopWidgetsHost::reloadPluginWidgets() {
  // Match on the id syntax, not the registry: a disabled plugin has already left it.
  std::erase_if(m_instances, [this](const auto& instance) {
    return scripting::isValidPluginEntryId(m_profile.widgets[instance->widgetIndex].type);
  });
  syncInstances();
}

void DesktopWidgetsHost::onOutputChange() {
  syncInstances();
  refreshWallpaperMasks();
}

void DesktopWidgetsHost::onSecondTick() {
  if (m_instances.empty()) {
    return;
  }

  const bool minuteBoundary = formatLocalTime("%S") == "00";
  for (auto& instance : m_instances) {
    if (instance->surface == nullptr || instance->widget == nullptr) {
      continue;
    }
    if (instance->widget->wantsSecondTicks()) {
      instance->surface->requestUpdateOnly();
    } else if (minuteBoundary) {
      instance->surface->requestUpdate();
    }
  }
}

bool DesktopWidgetsHost::wantsSecondTicks() const {
  for (const auto& instance : m_instances) {
    if (instance->widget != nullptr && instance->widget->wantsSecondTicks()) {
      return true;
    }
  }
  return false;
}

void DesktopWidgetsHost::requestUpdate() {
  for (auto& instance : m_instances) {
    if (instance->surface != nullptr) {
      instance->surface->requestUpdateOnly();
    }
  }
}

void DesktopWidgetsHost::requestLayout() {
  for (auto& instance : m_instances) {
    if (instance->surface != nullptr) {
      instance->surface->requestLayout();
    }
  }
}

void DesktopWidgetsHost::requestRedraw() {
  for (auto& instance : m_instances) {
    if (instance->surface != nullptr) {
      instance->surface->requestRedraw();
    }
  }
}

void DesktopWidgetsHost::syncInstances() {
  if (m_wayland == nullptr || m_renderContext == nullptr || m_factory == nullptr) {
    return;
  }

  for (std::size_t index = 0; index < m_profile.widgets.size(); ++index) {
    const auto& state = m_profile.widgets[index];
    const auto* output = state.enabled ? desktop_widgets::resolveStateOutput(*m_wayland, state) : nullptr;
    const auto it = std::ranges::find(m_instances, index, &DesktopWidgetInstance::widgetIndex);
    if (it != m_instances.end()) {
      auto& instance = **it;
      if (output != nullptr
          && instance.output == output->output
          && instance.effectiveOutputName == desktop_widgets::outputKey(*output)) {
        // The same connector and widget can have a different logical size, scale or transform.
        instance.canvasScale = desktop_widgets::canvasScale(m_profile, state, *output);
        instance.surface->requestUpdate();
        continue;
      }
      m_instances.erase(it);
    }
    if (output != nullptr) {
      createInstance(index, *output);
    }
  }
}

void DesktopWidgetsHost::createInstance(std::size_t widgetIndex, const WaylandOutput& output) {
  const auto& state = m_profile.widgets[widgetIndex];
  const float baseUiScale = m_config != nullptr ? m_config->config().accessibility.uiScale : 1.0F;
  auto widget = m_factory->create(
      state.type, state.settings, desktop_widgets::widgetContentScale(baseUiScale), output.connectorName
  );
  if (widget == nullptr) {
    return;
  }

  widget->create();
  widget->setBox(state.boxWidth, state.boxHeight);
  ScaledRenderer measureRenderer(*m_renderContext, output.configuredScale());
  widget->update(measureRenderer);
  widget->layout(measureRenderer);

  const float scale = desktop_widgets::canvasScale(m_profile, state, output);
  const auto geometry = desktop_widgets::resolveSurfaceGeometry(
      state, output, std::max(1.0F, widget->intrinsicWidth()) * scale,
      std::max(1.0F, widget->intrinsicHeight()) * scale, scale
  );

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = desktopWidgetNamespace(state),
      .layer = LayerShellLayer::Bottom,
      .anchor = LayerShellAnchor::Top | LayerShellAnchor::Left,
      .width = geometry.surfaceWidth,
      .height = geometry.surfaceHeight,
      .exclusiveZone = -1,
      .marginTop = geometry.marginTop,
      .marginLeft = geometry.marginLeft,
      .keyboard = LayerShellKeyboard::None,
      .defaultWidth = geometry.surfaceWidth,
      .defaultHeight = geometry.surfaceHeight,
      .alphaBlur = widget->hasVisibleBackground(),
  };

  auto instance = std::make_unique<DesktopWidgetInstance>();
  instance->widgetIndex = widgetIndex;
  instance->canvasScale = scale;
  instance->effectiveOutputName = desktop_widgets::outputKey(output);
  instance->output = output.output;
  instance->widget = std::move(widget);

  instance->surface = std::make_unique<LayerSurface>(*m_wayland, std::move(surfaceConfig));
  instance->surface->setRenderContext(m_renderContext);
  instance->surface->setAnimationManager(&instance->animations);

  auto* rawInstance = instance.get();
  instance->widget->setAnimationManager(&instance->animations);
  instance->widget->setUpdateCallback([rawInstance] {
    if (rawInstance->surface != nullptr) {
      rawInstance->surface->requestUpdateOnly();
    }
  });
  instance->widget->setLayoutCallback([rawInstance] {
    if (rawInstance->surface != nullptr) {
      rawInstance->surface->requestUpdate();
    }
  });
  instance->widget->setRedrawCallback([rawInstance] {
    if (rawInstance->surface != nullptr) {
      rawInstance->surface->requestRedraw();
    }
  });
  instance->widget->setFrameTickRequestCallback([rawInstance] {
    if (rawInstance->surface != nullptr) {
      rawInstance->surface->requestFrameTick();
    }
  });

  instance->surface->setConfigureCallback([rawInstance](std::uint32_t /*width*/, std::uint32_t /*height*/) {
    rawInstance->surface->requestLayout();
  });
  instance->surface->setPrepareFrameCallback([this, rawInstance](bool needsUpdate, bool needsLayout) {
    prepareFrame(*rawInstance, needsUpdate, needsLayout);
  });
  instance->surface->setFrameTickCallback([this, rawInstance](float deltaMs) {
    if (rawInstance->widget == nullptr || rawInstance->surface == nullptr || m_renderContext == nullptr) {
      return;
    }
    if (!rawInstance->widget->needsFrameTick()) {
      return;
    }
    m_renderContext->makeCurrent(rawInstance->surface->renderTarget());
    Renderer& renderer = rawInstance->surface->renderTarget().renderer();
    rawInstance->widget->onFrameTick(deltaMs, renderer);
  });

  if (!instance->surface->initialize(output.output)) {
    kLog.warn("desktop widgets host: failed to initialize widget {} on {}", state.id, instance->effectiveOutputName);
    return;
  }

  // The pre-surface measurement above bound retained render state (owned Image
  // textures, the sticker's frame renderer) to the stack-local ScaledRenderer.
  // initialize() wired the surface's RenderTarget (renderer context + content
  // scale seeded from this output), so rebind the whole widget tree to that
  // stable view before the temporary dies.
  instance->widget->rebindRenderer(instance->surface->renderTarget().renderer());

  // New surfaces stack on top. Recreate higher siblings in profile order on this output only.
  std::erase_if(m_instances, [widgetIndex, &output](const auto& other) {
    return other->widgetIndex > widgetIndex && other->output == output.output;
  });
  m_instances.push_back(std::move(instance));
}

void DesktopWidgetsHost::buildScene(DesktopWidgetInstance& instance) {
  if (instance.sceneRoot == nullptr) {
    instance.sceneRoot = ui::node({});
    instance.sceneRoot->setAnimationManager(&instance.animations);

    auto transformNode = ui::node({});
    instance.transformNode = instance.sceneRoot->addChild(std::move(transformNode));
    if (instance.widget != nullptr) {
      instance.transformNode->addChild(instance.widget->releaseRoot());
    }

    instance.inputDispatcher.setSceneRoot(instance.sceneRoot.get());
    if (m_wayland != nullptr) {
      instance.inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
        m_wayland->setCursorShape(serial, shape);
      });
    }

    if (instance.surface != nullptr) {
      instance.surface->setSceneRoot(instance.sceneRoot.get());
    }
  }
}

void DesktopWidgetsHost::updateWallpaperMask(DesktopWidgetInstance& instance) {
  if (instance.surface == nullptr || m_wayland == nullptr || m_config == nullptr || m_textureCache == nullptr) {
    return;
  }

  const auto maskIt = m_wallpaperMasks.find(instance.effectiveOutputName);
  const WaylandOutput* output = desktop_widgets::findOutputByKey(*m_wayland, instance.effectiveOutputName);
  if (maskIt == m_wallpaperMasks.end()
      || !maskIt->second.validated
      || output == nullptr
      || m_config->wallpaper().pathFor(instance.effectiveOutputName) != maskIt->second.descriptor.wallpaperPath) {
    applyWallpaperMask(instance, std::nullopt);
    return;
  }

  const auto fillMode = m_config->config().wallpaper.fillMode;
  maskIt->second.mask.setCoverage(wallpaperTextureCoverage(m_wayland->outputs(), output->name, fillMode));
  const TextureHandle texture = maskIt->second.mask.texture();
  if (!texture.valid() || texture.width <= 0 || texture.height <= 0) {
    applyWallpaperMask(instance, std::nullopt);
    return;
  }

  const WallpaperSpanParams span = fillMode == WallpaperFillMode::Span
      ? computeWallpaperSpanParams(m_wayland->outputs(), output->name)
      : WallpaperSpanParams{};
  applyWallpaperMask(
      instance,
      WallpaperMaskDrawParams{
          .texture = texture.id,
          .surfaceWidth = static_cast<float>(instance.surface->width()),
          .surfaceHeight = static_cast<float>(instance.surface->height()),
          .surfaceOffsetX = static_cast<float>(instance.surface->marginLeft()),
          .surfaceOffsetY = static_cast<float>(instance.surface->marginTop()),
          .outputWidth = desktop_widgets::outputLogicalWidth(*output),
          .outputHeight = desktop_widgets::outputLogicalHeight(*output),
          .imageWidth = static_cast<float>(texture.width),
          .imageHeight = static_cast<float>(texture.height),
          .fillMode = static_cast<float>(fillMode),
          .span = span,
      }
  );
}

void DesktopWidgetsHost::applyWallpaperMask(
    DesktopWidgetInstance& instance, const std::optional<WallpaperMaskDrawParams>& params
) {
  const bool changed = instance.wallpaperMask.setParams(params);
  instance.surface->setOverlayNode(params.has_value() ? &instance.wallpaperMask : nullptr);
  if (changed) {
    instance.surface->requestRedraw();
  }
}

void DesktopWidgetsHost::prepareFrame(DesktopWidgetInstance& instance, bool needsUpdate, bool needsLayout) {
  if (instance.widget == nullptr || instance.surface == nullptr || m_renderContext == nullptr) {
    return;
  }

  const WaylandOutput* output = m_wayland->outputs().find(instance.output);
  if (output == nullptr || !desktop_widgets::usableOutput(*output)) {
    return;
  }
  const auto& state = m_profile.widgets[instance.widgetIndex];
  m_renderContext->makeCurrent(instance.surface->renderTarget());
  Renderer& renderer = instance.surface->renderTarget().renderer();

  buildScene(instance);

  const float baseUiScale = m_config != nullptr ? m_config->config().accessibility.uiScale : 1.0F;
  instance.widget->setContentScale(desktop_widgets::widgetContentScale(baseUiScale));
  instance.widget->setBox(state.boxWidth, state.boxHeight);

  if (needsUpdate) {
    instance.widget->update(renderer);
  }
  if (needsLayout) {
    instance.widget->layout(renderer);
  }

  const float width = std::max(1.0F, instance.widget->intrinsicWidth());
  const float height = std::max(1.0F, instance.widget->intrinsicHeight());
  const float scale = instance.canvasScale;
  const auto geometry = desktop_widgets::resolveSurfaceGeometry(state, *output, width * scale, height * scale, scale);

  if (instance.surface->width() != geometry.surfaceWidth || instance.surface->height() != geometry.surfaceHeight) {
    instance.surface->requestSize(geometry.surfaceWidth, geometry.surfaceHeight);
  }
  instance.surface->setMargins(geometry.marginTop, 0, 0, geometry.marginLeft);
  updateWallpaperMask(instance);

  if (instance.sceneRoot != nullptr) {
    instance.sceneRoot->setFrameSize(
        static_cast<float>(instance.surface->width()), static_cast<float>(instance.surface->height())
    );
  }
  if (instance.transformNode != nullptr) {
    instance.transformNode->setFrameSize(width, height);
    instance.transformNode->setPosition(
        geometry.contentOffsetX - width * 0.5F, geometry.contentOffsetY - height * 0.5F
    );
    instance.transformNode->setRotation(state.rotationRad);
    float flipScaleX = 1.0F;
    float flipScaleY = 1.0F;
    desktop_widgets::widgetNodeScale(state, flipScaleX, flipScaleY);
    // InputDispatcher inverts this same transform for hit testing in widget coordinates.
    instance.transformNode->setScale(flipScaleX * scale, flipScaleY * scale);
  }

  if (instance.widget->needsFrameTick()) {
    instance.surface->requestFrameTick();
  }

  instance.surface->setAlphaBlur(instance.widget->hasVisibleBackground());
}

bool DesktopWidgetsHost::onPointerEvent(const PointerEvent& event) {
  if (m_instances.empty()) {
    return false;
  }

  wl_surface* eventSurface = event.surface;
  if (eventSurface == nullptr && m_wayland != nullptr) {
    eventSurface = m_wayland->lastPointerSurface();
  }

  DesktopWidgetInstance* target = nullptr;
  for (auto& instance : m_instances) {
    if (instance->surface != nullptr && instance->surface->wlSurface() == eventSurface) {
      target = instance.get();
      break;
    }
  }
  if (target == nullptr) {
    return false;
  }

  switch (event.type) {
  case PointerEvent::Type::Enter:
    target->inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
    break;
  case PointerEvent::Type::Leave:
    target->inputDispatcher.pointerLeave();
    break;
  case PointerEvent::Type::Motion:
    target->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
    break;
  case PointerEvent::Type::Button:
    target->inputDispatcher.pointerButton(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, event.pressed, event.serial,
        event.time, event.touch
    );
    break;
  case PointerEvent::Type::Axis:
    target->inputDispatcher.pointerAxis(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
        event.axisDiscrete, event.axisValue120, event.axisLines
    );
    break;
  }

  if (target->sceneRoot != nullptr && (target->sceneRoot->layoutDirty() || target->sceneRoot->paintDirty())) {
    if (target->sceneRoot->layoutDirty()) {
      target->surface->requestLayout();
    } else {
      target->surface->requestRedraw();
    }
  }

  return true;
}
