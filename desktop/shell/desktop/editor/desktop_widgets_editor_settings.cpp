#include "config/color_spec.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "shell/desktop/editor/desktop_widget_setting_controls.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "shell/dialogs/color_picker_dialog.h"
#include "shell/dialogs/glyph_picker_dialog.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"

#include <algorithm>
#include <linux/input-event-codes.h>

void DesktopWidgetsEditor::choosePath(const std::string& key, FileChooser::Options options) {
  openFileChooser(
      std::move(options),
      [this, key, id = m_selectedWidgetId, profile = m_snapshot.activeProfile](FileChooser::Result result) {
        if (result.status == FileChooser::Status::Selected
            && m_selectedWidgetId == id
            && m_snapshot.activeProfile == profile) {
          applySettingChange(profile, id, key, result.path.string(), true);
        }
      }
  );
}

void DesktopWidgetsEditor::chooseGlyph(const std::string& key, const std::string& value) {
  const std::weak_ptr<void> session = m_session;
  (void)GlyphPickerDialog::open(
      {.initialGlyph = value},
      [this, session, key, id = m_selectedWidgetId,
       profile = m_snapshot.activeProfile](std::optional<std::string> result) {
        if (result && !session.expired() && m_selectedWidgetId == id && m_snapshot.activeProfile == profile) {
          applySettingChange(profile, id, key, std::move(*result), true);
        }
      }
  );
}

void DesktopWidgetsEditor::chooseColor(const std::string& key, const std::string& value) {
  ColorPickerDialogOptions options;
  if (!value.empty()) {
    options.initialColor = resolveColorSpec(colorSpecFromConfigString(value));
  }
  const std::weak_ptr<void> session = m_session;
  (void)ColorPickerDialog::open(
      std::move(options),
      [this, session, key, id = m_selectedWidgetId, profile = m_snapshot.activeProfile](std::optional<Color> result) {
        if (result && !session.expired() && m_selectedWidgetId == id && m_snapshot.activeProfile == profile) {
          applySettingChange(profile, id, key, colorSpecToConfigString(fixedColorSpec(*result)), true);
        }
      }
  );
}

void DesktopWidgetsEditor::applySettingChange(
    const std::string& profile, const std::string& id, const std::string& key, WidgetSettingValue value,
    bool rebuildInspector
) {
  deferEditorMutation([this, profile, id, key, value = std::move(value), rebuildInspector]() mutable {
    auto found = m_snapshot.profiles.find(profile);
    if (found == m_snapshot.profiles.end()) {
      return;
    }
    auto state = std::ranges::find(found->second.widgets, id, &DesktopWidgetState::id);
    if (state == found->second.widgets.end()) {
      return;
    }
    if (const auto entry = state->settings.find(key); entry != state->settings.end() && entry->second == value) {
      return;
    }
    const auto* file = fileWidget(profile, id);
    desktop_settings::setDesktopWidgetSetting(*state, file, key, value);
    if (profile != m_snapshot.activeProfile) {
      return;
    }
    if (rebuildInspector) {
      requestLayout();
      return;
    }
    // Keep focus and the pointer grab on the control while typing or dragging a slider.
    auto* surface = findSurfaceForWidget(id);
    if (!surface) {
      return;
    }
    if (surface->inspectorReset) {
      surface->inspectorReset->setEnabled(desktop_settings::desktopWidgetSettingsChanged(*state, file));
    }
    auto& view = surface->views.at(id);
    m_renderContext->makeCurrent(surface->surface->renderTarget());
    Renderer& renderer = surface->surface->renderTarget().renderer();
    if (view.widget->applySetting(key, value, state->settings, renderer)) {
      surface->surface->requestUpdate();
    } else {
      auto widget = m_factory->create(state->type, state->settings, widgetContentScale(), surface->outputName);
      if (!widget) {
        requestLayout();
        return;
      }
      setUpWidget(*surface, *widget, *state);
      auto root = widget->releaseRoot();
      root->setHitTestVisible(false);
      root->setExcludeSubtreeFromTabOrder(true);
      // The outgoing widget still holds pointers into its released root until destruction.
      auto previous = view.transformNode->removeChild(view.transformNode->children().front().get());
      view.transformNode->addChild(std::move(root));
      view.widget = std::move(widget);
      surface->surface->requestLayout();
    }
  });
}

void DesktopWidgetsEditor::resetSelectedWidgetSettings() {
  deferEditorMutation([this, id = m_selectedWidgetId, profile = m_snapshot.activeProfile] {
    if (profile != m_snapshot.activeProfile) {
      return;
    }
    if (auto* state = findWidgetState(id)) {
      desktop_settings::resetDesktopWidgetSettings(*state, fileWidget(profile, id));
      requestLayout();
    }
  });
}

void DesktopWidgetsEditor::buildInspector(
    OverlaySurface& surface, Node& root, const DesktopWidgetState& selectedState
) {
  constexpr float gap = Style::spaceSm;
  constexpr float header = Style::controlHeightSm + 2 * Style::spaceXs;
  const float right = surface.toolbarX + surface.toolbar->width();
  const float bottom = surface.toolbarY + surface.toolbar->height();
  const float sideSpace = std::max(surface.toolbarX, root.width() - right);
  const bool beside = sideSpace >= 360.0F + 2 * gap;
  const float width = std::clamp((beside ? sideSpace : root.width()) - 2 * gap, 1.0F, 410.0F);
  const float room = beside ? root.height() : std::max(surface.toolbarY, root.height() - bottom);
  // Keep the initial inspector clear of the same edge bars as the toolbar.
  const float clearance = beside ? 2 * OverlaySurface::kEdgeClearance : OverlaySurface::kEdgeClearance + gap;
  const float maxHeight = std::clamp(room - 2 * header - clearance, Style::controlHeight, 680.0F);
  auto scroll = ui::scrollView({
      .state = &surface.inspectorScroll,
      .viewportPaddingH = Style::spaceMd,
      .width = width,
      .configure = [maxHeight](ScrollView& view) { view.setMaxHeight(maxHeight); },
  });
  auto* content = scroll->content();
  content->setDirection(FlexDirection::Vertical);
  content->setGap(Style::spaceSm);
  content->setPadding(Style::spaceMd, 0.0F);
  desktop_widgets::addHeading(*content, i18n::tr("desktop-widgets.editor.placement.section"));
  buildPlacementControls(surface, desktop_widgets::addCard(*content), selectedState);
  const bool hasSettings = desktop_widgets::addSettingControls(*content, selectedState, *this, width < 360.0F);
  std::unique_ptr<Flex> footer;
  if (hasSettings) {
    footer = ui::row(
        {.justify = FlexJustify::End,
         .paddingV = Style::spaceXs,
         .paddingH = Style::spaceMd,
         .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
         .fillWidth = true,
         .configure = [](Flex& flex) { flex.setStyleRadii(Radii(0.0F, 0.0F, Style::radiusXl, Style::radiusXl)); }},
        ui::button({
            .out = &surface.inspectorReset,
            .text = i18n::tr("desktop-widgets.editor.settings.reset"),
            .controlHeight = Style::controlHeightSm,
            .enabled = desktop_settings::desktopWidgetSettingsChanged(
                selectedState, fileWidget(m_snapshot.activeProfile, selectedState.id)
            ),
            .variant = ButtonVariant::Ghost,
            .onClick = [this] { resetSelectedWidgetSettings(); },
        })
    );
  }

  Flex* handle = nullptr;
  InputArea* drag = nullptr;
  auto panel =
      ui::column(
          {
              .align = FlexAlign::Stretch,
              .fill = colorSpecFromRole(ColorRole::Surface, 0.94F),
              .styleRadius = Style::radiusXl,
              .border = colorSpecFromRole(ColorRole::OutlineVariant),
              .borderWidth = Style::borderWidth,
              .clipChildren = true,
              .width = width,
          },
          ui::row(
              {
                  .align = FlexAlign::Center,
                  .gap = Style::spaceSm,
                  .paddingV = Style::spaceXs,
                  .paddingH = Style::spaceMd,
                  .fill = colorSpecFromRole(ColorRole::SurfaceContainer, 0.85F),
                  .minHeight = Style::controlHeightSm,
                  .fillWidth = true,
                  .configure =
                      [](Flex& flex) { flex.setStyleRadii(Radii(Style::radiusXl, Style::radiusXl, 0.0F, 0.0F)); },
              },
              ui::row(
                  {.out = &handle,
                   .align = FlexAlign::Center,
                   .gap = Style::spaceSm,
                   .minHeight = Style::controlHeightSm,
                   .flexGrow = 1.0F},
                  ui::glyph({.glyph = "menu-2", .glyphSize = 14.0F}),
                  ui::label({
                      .text = desktop_settings::desktopWidgetTypeLabel(selectedState.type),
                      .font = {.size = Style::fontSizeBody, .weight = FontWeight::Bold},
                      .minWidth = 0.0F,
                      .ellipsize = TextEllipsize::End,
                      .flexGrow = 1.0F,
                  }),
                  ui::inputArea({
                      .out = &drag,
                      .cursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE,
                      .zIndex = 1,
                      .participatesInLayout = false,
                      .onPress =
                          [this, output = surface.outputName](const InputArea::PointerData& data) {
                            if (data.button == BTN_LEFT && data.pressed) {
                              startInspectorDrag(output);
                            }
                          },
                  })
              ),
              ui::button(
                  {
                      .glyph = "close",
                      .glyphSize = 12.0F,
                      .controlHeight = Style::controlHeightSm,
                      .variant = ButtonVariant::Ghost,
                      .paddingH = Style::spaceSm,
                      .onClick =
                          [this] {
                            deferEditorMutation([this] {
                              m_inspectorOpen = false;
                              requestLayout();
                            });
                          },
                  }
              )
          ),
          std::move(scroll)
      );
  if (footer) {
    panel->addChild(std::move(footer));
  }
  panel->layout(surface.surface->renderTarget().renderer());
  drag->setFrameSize(handle->width(), handle->height());
  auto wrapper = ui::inputArea({.frameWidth = width, .frameHeight = panel->height(), .zIndex = 201});
  wrapper->addChild(std::move(panel));
  surface.inspector = root.addChild(std::move(wrapper));
  if (!surface.inspectorMoved) {
    if (beside) {
      surface.inspectorX = root.width() - right >= surface.toolbarX ? right + gap : surface.toolbarX - width - gap;
      surface.inspectorY = std::clamp(
          surface.toolbarY, OverlaySurface::kEdgeClearance,
          std::max(
              OverlaySurface::kEdgeClearance,
              root.height() - surface.inspector->height() - OverlaySurface::kEdgeClearance
          )
      );
    } else {
      surface.inspectorX = surface.toolbarX + (surface.toolbar->width() - width) * 0.5F;
      surface.inspectorY = root.height() - bottom >= surface.toolbarY
          ? bottom + gap
          : surface.toolbarY - surface.inspector->height() - gap;
    }
  }
  clampInspectorPosition(surface, surface.inspector->width(), surface.inspector->height());
  surface.inspector->setPosition(surface.inspectorX, surface.inspectorY);
}
