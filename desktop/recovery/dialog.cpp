#include "recovery/dialog.h"

#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "theme/generator/palette_generator.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"

#include <stdexcept>

namespace pollen::desktop::recovery {
  namespace {
    const LayerSurfaceConfig kRecoveryPanel{
        .nameSpace = "pollen-desktop-recovery",
        .layer = LayerShellLayer::Overlay,
        .width = 428,
        .height = 178,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
    };
  } // namespace

  Dialog::Dialog(WaylandConnection& connection) : m_connection(connection), m_surface(connection, kRecoveryPanel) {
    // Desktop may have crashed while loading a plugin or applying a user theme.
    i18n::Service::instance().init();
    const auto* colors = theme::findBuiltinPalette("Pollen");
    if (!colors) {
      throw std::runtime_error("Missing built-in palette");
    }
    setPalette(theme::mapGeneratedPaletteMode(theme::expandBuiltinPalette(*colors).dark));
    m_shared.initialize(connection.display());
    m_render.initialize(m_shared);
    const auto title = i18n::tr("recovery.title");
    Button* restart = nullptr;
    m_root = ui::column(
        {.align = FlexAlign::Stretch,
         .justify = FlexJustify::Center,
         .gap = 22.F,
         .padding = 24.F,
         .fill = m_connection.materials() ? clearColorSpec() : colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusXl},
        ui::row(
            {.align = FlexAlign::Start, .gap = Style::spaceLg},
            ui::row(
                {.align = FlexAlign::Center,
                 .justify = FlexJustify::Center,
                 .fill = colorSpecFromRole(ColorRole::PrimaryContainer),
                 .styleRadius = Style::radiusLg,
                 .width = 44.F,
                 .height = 44.F},
                ui::glyph(
                    {.glyph = "device-desktop-exclamation",
                     .glyphSize = 26.F,
                     .color = colorSpecFromRole(ColorRole::OnPrimaryContainer)}
                )
            ),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm, .flexGrow = 1.F},
                ui::label(
                    {.text = title,
                     .font = {.size = 19.F, .weight = FontWeight::Bold},
                     .color = colorSpecFromRole(ColorRole::OnSurface)}
                ),
                ui::label(
                    {.text = i18n::tr("recovery.message"),
                     .font = {.size = 14.F},
                     .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                     .maxLines = 4}
                )
            )
        ),
        ui::row(
            {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
            ui::button(
                {.text = i18n::tr("recovery.dismiss"),
                 .controlHeight = 36.F,
                 .variant = ButtonVariant::Outline,
                 .onClick = [this] { m_choice = Choice::Dismiss; }}
            ),
            ui::button(
                {.out = &restart,
                 .text = i18n::tr("recovery.restart"),
                 .glyph = "refresh",
                 .controlHeight = 36.F,
                 .variant = ButtonVariant::Primary,
                 .onClick = [this] { m_choice = Choice::Restart; }}
            )
        )
    );
    m_restart = restart->inputArea();
    m_root->setAnimationManager(&m_animations);
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setSceneRoot(m_root.get());
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setPrepareFrameCallback([this](bool, bool) {
      if (m_render.makeCurrent(m_surface.renderTarget())) {
        auto material = shell::sharedMaterial({.outlineWidth = Style::borderWidth});
        material.detached = true;
        material.width = static_cast<float>(m_surface.width());
        material.height = static_cast<float>(m_surface.height());
        material.radii = Style::scaledRadiusXl();
        m_surface.setMaterial(material);
        m_root->setSize(material.width, material.height);
        m_root->layout(m_surface.renderTarget().renderer());
      }
    });
    m_surface.setClosedCallback([this] { m_choice = Choice::Dismiss; });
    if (!m_surface.initialize(nullptr)) {
      throw std::runtime_error("Cannot open recovery panel");
    }
    m_input.setSceneRoot(m_root.get());
    m_input.setFocus(m_restart);
    m_input.setCursorShapeCallback([this](auto serial, auto shape) { m_connection.setCursorShape(serial, shape); });
    m_connection.setPointerEventCallback([this](const auto& event) { pointer(event); });
    m_connection.setKeyboardEventCallback([this](const auto& event) { keyboard(event); });
  }

  Dialog::~Dialog() {
    m_connection.setKeyboardEventCallback({});
    m_connection.setPointerEventCallback({});
    m_input.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
  }

  void Dialog::pointer(const PointerEvent& event) {
    if (event.surface != m_surface.wlSurface()) {
      return;
    }
    const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_input.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      m_input.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_input.pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      break;
    case PointerEvent::Type::Axis:
      break;
    }
  }

  void Dialog::keyboard(const KeyboardEvent& event) {
    if (!event.pressed || event.repeat || event.preedit) {
      return;
    }
    if (KeySymbol::isTab(event.sym) && (event.modifiers == 0 || event.modifiers == KeyMod::Shift)) {
      m_input.cycleTabFocus(event.modifiers == KeyMod::Shift || event.sym == XKB_KEY_ISO_Left_Tab);
    } else if (event.modifiers == 0 && KeySymbol::isEscape(event.sym)) {
      m_choice = Choice::Dismiss;
    } else if (event.modifiers == 0 && KeySymbol::isEnterOrSpace(event.sym)) {
      m_choice = m_input.focusedArea() == m_restart ? Choice::Restart : Choice::Dismiss;
    }
  }
} // namespace pollen::desktop::recovery
