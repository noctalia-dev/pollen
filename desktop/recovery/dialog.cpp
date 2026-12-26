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

  Dialog::Dialog(WaylandConnection& connection) : Panel(connection, kRecoveryPanel) {
    // Desktop may have crashed while loading a plugin or applying a user theme.
    i18n::Service::instance().init();
    const auto* colors = theme::findBuiltinPalette("Pollen");
    if (!colors) {
      throw std::runtime_error("Missing built-in palette");
    }
    setPalette(theme::mapGeneratedPaletteMode(theme::expandBuiltinPalette(*colors).dark));
    const auto title = i18n::tr("recovery.title");
    Button* restart = nullptr;
    auto root = ui::column(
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
    show(std::move(root), m_restart);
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
