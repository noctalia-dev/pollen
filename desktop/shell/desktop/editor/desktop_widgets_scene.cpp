#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "shell/bar/bar.h"
#include "shell/bar/bar_reserved_zone.h"
#include "shell/bar/widget_reorder.h"
#include "shell/control_center/control_center_panel.h"
#include "shell/control_center/home_editor.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "shell/dialogs/dialog_popup_host.h"
#include "shell/render/wallpaper_node.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wallpaper/wallpaper.h"
#include "shell/wallpaper/wallpaper_geometry.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>

namespace {
  constexpr float kRotatePadding = 14.0F;
  constexpr float kHandleSize = 14.0F;
  constexpr float kShadowExpand = 1.0F;
  const ColorSpec kShadowColor = colorSpecFromRole(ColorRole::Shadow, 0.45F);

  void addGrid(Node& root, const DesktopWidgetsGridState& grid) {
    const auto addAxis = [&](bool vertical, float span) {
      const float center = span * 0.5F;
      const auto line = [&](float position, float thickness, ColorSpec fill) {
        auto box = ui::box({.fill = fill});
        const float start = position - thickness * 0.5F;
        box->setPosition(vertical ? start : 0.0F, vertical ? 0.0F : start);
        box->setFrameSize(vertical ? thickness : root.width(), vertical ? root.height() : thickness);
        box->setHitTestVisible(false);
        box->setZIndex(2);
        root.addChild(std::move(box));
      };
      if (grid.visible && grid.cellSize > 0) {
        const auto cell = static_cast<float>(grid.cellSize);
        for (int i = 1; static_cast<float>(i) * cell <= center; ++i) {
          const bool major = i % std::max(1, grid.majorInterval) == 0;
          const auto fill =
              colorSpecFromRole(major ? ColorRole::Primary : ColorRole::OutlineVariant, major ? 0.18F : 0.08F);
          const float distance = static_cast<float>(i) * cell;
          line(center - distance, 1.0F, fill);
          line(center + distance, 1.0F, fill);
        }
      }
      line(center, 3.0F, colorSpecFromRole(ColorRole::Primary, 0.35F));
    };
    addAxis(true, root.width());
    addAxis(false, root.height());
  }

  void expand(auto& node, float width, float height, float padding) {
    node.setPosition(-padding, -padding);
    node.setFrameSize(width + 2.0F * padding, height + 2.0F * padding);
  }
} // namespace

DesktopWidgetsEditor::OverlaySurface::~OverlaySurface() {
  if (surface && surface->wlSurface()) {
    DialogPopupHost::closeChildPopups(surface->wlSurface());
    clearScene();
  }
}

void DesktopWidgetsEditor::OverlaySurface::clearScene() {
  if (selectPopup) {
    selectPopup->closeSelectDropdown();
  }
  inputDispatcher.setSceneRoot(nullptr);
  TooltipManager::instance().forceDestroyForParent(surface->layerSurface());
  surface->setSceneRoot(nullptr);
  if (home) {
    home->unmount();
  }
  views.clear();
  borders.clear();
  sceneRoot.reset();
  selectionFrame = nullptr;
  lassoBox = nullptr;
  toolbar = nullptr;
  profileNameFocus = nullptr;
  inspector = nullptr;
  inspectorReset = nullptr;
}

void DesktopWidgetsEditor::OverlaySurface::syncWallpaper(const DesktopWidgetsEditor& editor) {
  const auto preview = editor.m_wallpaper ? editor.m_wallpaper->preview(output) : Wallpaper::Preview{};
  wallpaperFill->setFill(preview.background);
  const auto& texture = preview.texture;
  wallpaper->setTextures(
      texture.id, {}, static_cast<float>(texture.width), static_cast<float>(texture.height), 0.0F, 0.0F
  );
  const auto mode = editor.m_config->config().wallpaper.fillMode;
  wallpaper->setFillMode(mode);
  wallpaper->setFillColor(preview.background);
  if (mode == WallpaperFillMode::Span) {
    const auto& outputs = editor.m_wayland->outputs();
    if (const auto* current = outputs.find(output)) {
      wallpaper->setSpan(computeWallpaperSpanParams(outputs, current->name));
    }
  }
}

void DesktopWidgetsEditor::setUpWidget(
    OverlaySurface& surface, DesktopWidget& widget, const DesktopWidgetState& state
) {
  widget.create();
  widget.setEditorPreview(true);
  widget.setAnimationManager(&surface.animations);
  widget.setUpdateCallback([&surface] { surface.surface->requestUpdateOnly(); });
  widget.setLayoutCallback([&surface] { surface.surface->requestUpdate(); });
  widget.setRedrawCallback([&surface] { surface.surface->requestRedraw(); });
  widget.setFrameTickRequestCallback([&surface] { surface.surface->requestFrameTick(); });
  widget.setBox(state.boxWidth, state.boxHeight);
  auto& renderer = surface.surface->renderTarget().renderer();
  widget.update(renderer);
  widget.layout(renderer);
}

void DesktopWidgetsEditor::applyViewState(EditorWidgetView& view, const DesktopWidgetState& state) {
  const auto* output = desktop_widgets::resolveStateOutput(*m_wayland, state);
  if (!output) {
    return;
  }
  const float width = std::max(1.0F, view.widget->intrinsicWidth());
  const float height = std::max(1.0F, view.widget->intrinsicHeight());
  view.canvasScale = desktop_widgets::canvasScale(m_snapshot.profile(), state, *output);
  view.intrinsicWidth = width * view.canvasScale;
  view.intrinsicHeight = height * view.canvasScale;
  const auto center =
      desktop_widgets::resolvePlacement(state, *output, view.intrinsicWidth, view.intrinsicHeight, view.canvasScale);
  view.cx = center.cx;
  view.cy = center.cy;
  auto& node = *view.transformNode;
  node.setFrameSize(width, height);
  node.setPosition(view.cx - width * 0.5F, view.cy - height * 0.5F);
  node.setRotation(state.rotationRad);
  float scaleX, scaleY;
  desktop_widgets::widgetNodeScale(state, scaleX, scaleY);
  node.setScale(scaleX * view.canvasScale, scaleY * view.canvasScale);
  node.setOpacity(state.enabled ? 1.0F : 0.25F);
}

void DesktopWidgetsEditor::OverlaySurface::buildBarLabels(DesktopWidgetsEditor& editor) {
  for (const auto& instance : editor.m_bar->instances()) {
    if (instance->output != output || instance->released()) {
      continue;
    }
    const auto& bar = instance->barConfig;
    const auto* const scope = pollen::desktop::bar::hasMonitorLayout(bar) ? "bar-editor.local" : "bar-editor.shared";
    auto badge = ui::row(
        {.paddingV = Style::spaceXs,
         .paddingH = Style::spaceMd,
         .fill = colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusMd,
         .border = colorSpecFromRole(ColorRole::Primary)},
        ui::label({.text = bar.name + " · " + i18n::tr(scope), .maxWidth = sceneRoot->width() * 0.5F})
    );
    badge->layout(surface->renderTarget().renderer());
    const float inset = static_cast<float>(barEdgeLayerMargin(bar) + bar.bodyThickness()) + Style::spaceXs;
    const float roomX = sceneRoot->width() - badge->width();
    const float roomY = sceneRoot->height() - badge->height();
    const float x = bar.position == "left" ? inset : bar.position == "right" ? roomX - inset : roomX * 0.5F;
    const float y = bar.position == "top" ? inset : bar.position == "bottom" ? roomY - inset : roomY * 0.5F;
    if (!toolbarMoved && bar.position == "top") {
      toolbarY = std::max(toolbarY, y + badge->height() + Style::spaceMd);
    }
    badge->setPosition(std::round(x), std::round(y));
    badge->setHitTestVisible(false);
    badge->setZIndex(110);
    sceneRoot->addChild(std::move(badge));
  }
}

void DesktopWidgetsEditor::OverlaySurface::rebuild(DesktopWidgetsEditor& editor) {
  clearScene();
  const auto width = static_cast<float>(surface->width());
  const auto height = static_cast<float>(surface->height());
  sceneRoot =
      ui::inputArea({.enabled = false, .frameWidth = width, .frameHeight = height, .animationManager = &animations});
  sceneRoot->setPopupContext(selectPopup.get());
  // A missing or transparent wallpaper must never show windows through the overlay.
  sceneRoot->addChild(ui::box({.fill = colorSpecFromRole(ColorRole::Surface), .width = width, .height = height}));
  sceneRoot->addChild(ui::box({.out = &wallpaperFill, .width = width, .height = height}));
  wallpaper = static_cast<WallpaperNode*>(sceneRoot->addChild(std::make_unique<WallpaperNode>()));
  wallpaper->setSize(width, height);
  syncWallpaper(editor);
  if (editor.m_mode != Mode::ControlCenter) {
    home.reset();
  }
  if (!editor.m_original.enabled || editor.m_mode == Mode::ControlCenter) {
    buildToolbar(editor);
    if (editor.m_mode == Mode::ControlCenter) {
      if (!home) {
        home = std::make_unique<control_center::HomeEditor>(
            editor.m_controlCenter->createHome(), editor.m_homeEdits.draft, output
        );
      }
      home->mount(
          *sceneRoot, [wayland = editor.m_wayland](auto serial, auto shape) { wayland->setCursorShape(serial, shape); },
          editor.m_config->config(), kEdgeClearance + toolbar->height() + Style::spaceMd, height - kEdgeClearance
      );
    }
    surface->setSceneRoot(sceneRoot.get());
    inputDispatcher.setSceneRoot(sceneRoot.get());
    return;
  }
  if (editor.m_mode == Mode::Desktop) {
    sceneRoot->addChild(
        ui::inputArea({
            .frameWidth = width,
            .frameHeight = height,
            .zIndex = 1,
            .onPress = [this, &editor](const InputArea::PointerData& data) {
              if (data.pressed) {
                editor.startLassoDrag(outputName);
              }
            },
        })
    );
    addGrid(*sceneRoot, editor.m_snapshot.grid);
    sceneRoot->addChild(
        ui::box({
            .out = &lassoBox,
            .fill = colorSpecFromRole(ColorRole::Primary, 0.12F),
            .border = colorSpecFromRole(ColorRole::Primary),
            .visible = false,
        })
    );
    lassoBox->setHitTestVisible(false);
    lassoBox->setZIndex(150);
  }

  for (const auto& draft : editor.m_snapshot.widgets()) {
    const auto& state = editor.m_drag.displayed(draft);
    const auto* target = desktop_widgets::resolveStateOutput(*editor.m_wayland, state);
    if (!target || target->output != output) {
      continue;
    }
    auto widget = editor.m_factory->create(state.type, state.settings, editor.widgetContentScale(), outputName);
    if (!widget) {
      continue;
    }
    editor.setUpWidget(*this, *widget, state);
    auto& view = views[state.id];
    view.widget = std::move(widget);
    auto body = ui::inputArea({
        .out = &view.transformNode,
        .acceptedButtons = InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}),
        .zIndex = editor.isWidgetSelected(state.id) ? 100 : 4,
        .onPress = [&editor, id = state.id](const InputArea::PointerData& data) {
          if (!data.pressed || editor.m_drag.mode != DragMode::None) {
            return;
          }
          if (editor.m_mode == Mode::Bars) {
            editor.setSingleSelection(id);
            editor.setMode(Mode::Desktop);
            return;
          }
          if (data.button == BTN_RIGHT) {
            editor.setSingleSelection(id);
            editor.m_inspectorOpen = true;
            editor.requestLayout();
          } else {
            editor.handleWidgetPress(id);
          }
        },
    });
    editor.applyViewState(view, state);
    auto root = view.widget->releaseRoot();
    root->setHitTestVisible(false);
    root->setExcludeSubtreeFromTabOrder(true);
    body->addChild(std::move(root));
    sceneRoot->addChild(std::move(body));
  }
  if (editor.m_mode == Mode::Desktop) {
    buildSelection(editor);
  }
  buildToolbar(editor);
  const auto* selected = editor.findWidgetState(editor.m_selectedWidgetId);
  if (!selected) {
    editor.m_inspectorOpen = false;
    inspectorMoved = false;
  }
  if (inspectorWidgetId != editor.m_selectedWidgetId) {
    inspectorWidgetId = editor.m_selectedWidgetId;
    inspectorScroll.offset = 0.0F;
  }
  if (selected && editor.m_inspectorOpen) {
    editor.buildInspector(*this, *sceneRoot, *selected);
  }
  surface->setSceneRoot(sceneRoot.get());
  inputDispatcher.setSceneRoot(sceneRoot.get());
  if (profileNameFocus) {
    inputDispatcher.setFocus(profileNameFocus);
  }
}

void DesktopWidgetsEditor::prepareFrame(OverlaySurface& surface, bool needsUpdate, bool needsLayout) {
  auto& target = surface.surface->renderTarget();
  m_renderContext->makeCurrent(target);
  auto& renderer = target.renderer();
  const bool rebuild = std::exchange(surface.sceneRebuildRequested, false) || !surface.sceneRoot;
  if (rebuild) {
    surface.rebuild(*this);
  } else if (!surface.home && m_original.enabled && (needsUpdate || needsLayout)) {
    for (const auto& draft : m_snapshot.widgets()) {
      const auto it = surface.views.find(draft.id);
      if (it == surface.views.end()) {
        continue;
      }
      auto& view = it->second;
      if (needsUpdate) {
        view.widget->update(renderer);
      }
      if (needsLayout) {
        view.widget->layout(renderer);
        applyViewState(view, m_drag.displayed(draft));
      }
    }
    if (needsLayout) {
      updateSelectionVisuals(surface);
    }
  }
  if (needsLayout || rebuild) {
    surface.sceneRoot->layout(renderer);
  }
  if (surface.home && (needsUpdate || needsLayout || rebuild)) {
    surface.home->layout(renderer);
  }
  if (std::ranges::any_of(surface.views, [](const auto& entry) { return entry.second.widget->needsFrameTick(); })) {
    surface.surface->requestFrameTick();
  }
}

void DesktopWidgetsEditor::SelectionBorder::build(Node& root) {
  auto frame = ui::node({.out = &transform, .zIndex = 102, .hitTestVisible = false});
  frame->addChild(
      ui::box(
          {.out = &shadow,
           .border = kShadowColor,
           .borderWidth = 2.0F + kShadowExpand * 2.0F,
           .styleRadius = Style::radiusMd + kShadowExpand}
      )
  );
  frame->addChild(
      ui::box(
          {.out = &border,
           .border = colorSpecFromRole(ColorRole::Primary),
           .borderWidth = 2.0F,
           .styleRadius = Style::radiusMd}
      )
  );
  root.addChild(std::move(frame));
}

void DesktopWidgetsEditor::SelectionBorder::position(const EditorWidgetView& view) {
  transform->setFrameSize(view.intrinsicWidth, view.intrinsicHeight);
  transform->setPosition(view.cx - view.intrinsicWidth * 0.5F, view.cy - view.intrinsicHeight * 0.5F);
  transform->setRotation(view.transformNode->rotation());
  expand(*shadow, view.intrinsicWidth, view.intrinsicHeight, kShadowExpand);
  border->setFrameSize(view.intrinsicWidth, view.intrinsicHeight);
}

void DesktopWidgetsEditor::OverlaySurface::buildSelection(DesktopWidgetsEditor& editor) {
  for (const auto& id : editor.m_selectedWidgetIds) {
    if (views.contains(id)) {
      borders[id].build(*sceneRoot);
    }
  }
  if (const auto it = views.find(editor.m_selectedWidgetId); it != views.end()) {
    it->second.transformNode->setZIndex(101);
    auto frame = ui::node({.out = &selectionFrame, .zIndex = 100});
    constexpr float radius = Style::radiusMd + kRotatePadding;
    frame->addChild(
        ui::box(
            {.out = &rotationRingShadow,
             .border = kShadowColor,
             .borderWidth = 1.0F + kShadowExpand * 2.0F,
             .styleRadius = radius + kShadowExpand}
        )
    );
    frame->addChild(
        ui::box({.out = &rotationRing, .border = colorSpecFromRole(ColorRole::Primary), .styleRadius = radius})
    );
    frame->addChild(ui::inputArea({.out = &rotateArea, .onPress = [&editor](const InputArea::PointerData& data) {
                                     if (data.pressed) {
                                       editor.startDrag(DragMode::Rotate, editor.m_selectedWidgetId);
                                     }
                                   }}));
    sceneRoot->addChild(std::move(frame));
    for (std::size_t i = 0; i < scaleHandles.size(); ++i) {
      sceneRoot
          ->addChild(
              ui::box(
                  {.out = &scaleHandleShadows[i],
                   .border = kShadowColor,
                   .styleRadius = Style::radiusSm + kShadowExpand}
              )
          )
          ->setZIndex(103);
      sceneRoot
          ->addChild(
              ui::box(
                  {.out = &scaleHandles[i],
                   .fill = colorSpecFromRole(ColorRole::Primary),
                   .styleRadius = Style::radiusSm}
              )
          )
          ->setZIndex(104);
      sceneRoot->addChild(
          ui::inputArea(
              {.out = &scaleAreas[i], .zIndex = 105, .onPress = [&editor, i](const InputArea::PointerData& data) {
                 if (data.pressed) {
                   editor.startDrag(DragMode::Scale, editor.m_selectedWidgetId, i);
                 }
               }}
          )
      );
    }
  }
  editor.updateSelectionVisuals(*this);
}

void DesktopWidgetsEditor::updateSelectionVisuals(OverlaySurface& surface) {
  for (const auto& [id, view] : surface.views) {
    if (auto it = surface.borders.find(id); it != surface.borders.end()) {
      it->second.position(view);
    }
  }
  const auto it = surface.views.find(m_selectedWidgetId);
  if (!surface.selectionFrame || it == surface.views.end()) {
    return;
  }
  const auto& view = it->second;
  const float w = view.intrinsicWidth;
  const float h = view.intrinsicHeight;
  const float rotation = view.transformNode->rotation();
  surface.selectionFrame->setFrameSize(w, h);
  surface.selectionFrame->setPosition(view.cx - w * 0.5F, view.cy - h * 0.5F);
  surface.selectionFrame->setRotation(rotation);
  expand(*surface.rotationRingShadow, w, h, kRotatePadding + kShadowExpand);
  expand(*surface.rotationRing, w, h, kRotatePadding);
  expand(*surface.rotateArea, w, h, kRotatePadding);
  const float cosR = std::cos(rotation);
  const float sinR = std::sin(rotation);
  for (std::size_t i = 0; i < surface.scaleHandles.size(); ++i) {
    const float localX = (i % 2 == 0 ? -0.5F : 0.5F) * w;
    const float localY = (i < 2 ? -0.5F : 0.5F) * h;
    const float x = view.cx + localX * cosR - localY * sinR;
    const float y = view.cy + localX * sinR + localY * cosR;
    const auto center = [x, y](auto& node, float size) {
      node.setPosition(x - size * 0.5F, y - size * 0.5F);
      node.setFrameSize(size, size);
    };
    center(*surface.scaleHandleShadows[i], kHandleSize + kShadowExpand * 2.0F);
    center(*surface.scaleHandles[i], kHandleSize);
    center(*surface.scaleAreas[i], kHandleSize * 1.5F);
  }
}
