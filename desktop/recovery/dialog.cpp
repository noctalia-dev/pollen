#include "recovery/dialog.h"

#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "i18n/i18n.h"
#include "prompt/loop.h"
#include "theme/generator/palette_generator.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"

#include <glib-unix.h>
#include <stdexcept>
#include <unistd.h>

namespace pollen::desktop::recovery {
  namespace {
    const LayerSurfaceConfig kRecoveryPanel{
        .nameSpace = "pollen-desktop-recovery",
        .layer = LayerShellLayer::Overlay,
        .width = 456,
        .height = 178,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
    };
  } // namespace

  bool askToRestart() {
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to Wayland");
    }
    Dialog dialog(connection, Problem::Unresponsive);
    bool responded = false;
    const auto source = g_unix_fd_add(
        STDIN_FILENO, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
        [](int, GIOCondition, gpointer data) -> gboolean {
          *static_cast<bool*>(data) = true;
          return G_SOURCE_CONTINUE;
        },
        &responded
    );
    prompt::run(connection, [&] { return !responded && dialog.choice() == Choice::Waiting; });
    g_source_remove(source);
    return !responded && dialog.choice() == Choice::Restart;
  }

  RecoveryPanel::RecoveryPanel(WaylandConnection& connection, LayerSurfaceConfig config)
      : Panel(connection, std::move(config)) {
    // Desktop may have crashed while loading a plugin or applying a user theme.
    i18n::Service::instance().init();
    const auto* colors = theme::findBuiltinPalette("Pollen");
    if (!colors) {
      throw std::runtime_error("Missing built-in palette");
    }
    setPalette(theme::mapGeneratedPaletteMode(theme::expandBuiltinPalette(*colors).dark));
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
  }

  Dialog::Dialog(WaylandConnection& connection, Problem problem) : RecoveryPanel(connection, kRecoveryPanel) {
    const bool frozen = problem == Problem::Unresponsive;
    auto root = ui::column(
        {.align = FlexAlign::Stretch,
         .justify = FlexJustify::Center,
         .gap = 18.F,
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
                    {.text = i18n::tr(frozen ? "recovery.unresponsive-title" : "recovery.title"),
                     .font = {.size = 19.F, .weight = FontWeight::Bold},
                     .color = colorSpecFromRole(ColorRole::OnSurface)}
                ),
                ui::label(
                    {.text = i18n::tr(frozen ? "recovery.unresponsive-message" : "recovery.message"),
                     .font = {.size = 14.F},
                     .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                     .maxLines = 4}
                )
            )
        )
    );
    auto actions = ui::row({.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm});
    if (!frozen) {
      const auto toggle = [this] {
        const bool open = !m_options->visible();
        m_options->setVisible(open);
        m_troubleshooting->setGlyph(open ? "chevron-up" : "chevron-down");
        surface().requestLayout();
      };
      actions->addChild(
          ui::button(
              {.out = &m_troubleshooting,
               .text = i18n::tr("recovery.troubleshooting"),
               .glyph = "chevron-down",
               .controlHeight = 36.F,
               .variant = ButtonVariant::Ghost,
               .paddingH = Style::spaceSm,
               .onClick = toggle}
          )
      );
      actions->addChild(ui::spacer());
    }
    Button* primary = nullptr;
    actions->addChild(
        ui::button(
            {.text = i18n::tr(frozen ? "recovery.restart" : "recovery.dismiss"),
             .controlHeight = 36.F,
             .variant = ButtonVariant::Outline,
             .onClick = [this, frozen] { m_choice = frozen ? Choice::Restart : Choice::Dismiss; }}
        )
    );
    actions->addChild(
        ui::button(
            {.out = &primary,
             .text = i18n::tr(frozen ? "recovery.wait" : "recovery.restart"),
             .glyph = frozen ? "clock" : "refresh",
             .controlHeight = 36.F,
             .variant = ButtonVariant::Primary,
             .onClick = [this, frozen] { m_choice = frozen ? Choice::Dismiss : Choice::Restart; }}
        )
    );
    root->addChild(std::move(actions));
    if (!frozen) {
      const auto description = i18n::tr(
          problem == Problem::StoppedWithoutPlugins ? "recovery.plugins-skipped" : "recovery.plugins-description"
      );
      root->addChild(
          ui::column(
              {.out = &m_options,
               .align = FlexAlign::Stretch,
               .gap = Style::spaceMd,
               .padding = Style::spaceLg,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
               .styleRadius = Style::radiusLg,
               .visible = false},
              ui::label(
                  {.text = description,
                   .font = {.size = 14.F},
                   .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                   .maxLines = 5}
              ),
              ui::row(
                  {.align = FlexAlign::Center, .gap = Style::spaceSm},
                  ui::button(
                      {.text = i18n::tr("recovery.restart-without-plugins"),
                       .controlHeight = 36.F,
                       .variant = ButtonVariant::Outline,
                       .onClick = [this] { m_choice = Choice::RestartWithoutPlugins; }}
                  ),
                  ui::spacer(),
                  ui::button(
                      {.text = i18n::tr("recovery.view-reports"),
                       .glyph = "file-text",
                       .controlHeight = 36.F,
                       .variant = ButtonVariant::Ghost,
                       .onClick = [this] { m_choice = Choice::Reports; }}
                  )
              )
          )
      );
    }
    show(std::move(root), primary->inputArea(), kRecoveryPanel.width);
  }

  void RecoveryPanel::keyboard(const KeyboardEvent& event) {
    if (!event.pressed || event.repeat || event.preedit) {
      return;
    }
    if (KeySymbol::isTab(event.sym) && (event.modifiers == 0 || event.modifiers == KeyMod::Shift)) {
      m_input.cycleTabFocus(event.modifiers == KeyMod::Shift || event.sym == XKB_KEY_ISO_Left_Tab);
    } else if (event.modifiers == 0 && KeySymbol::isEscape(event.sym)) {
      close();
    } else if (event.modifiers == 0 && KeySymbol::isEnterOrSpace(event.sym)) {
      m_input.keyEvent(event.sym, event.utf32, event.modifiers, true);
    }
  }
} // namespace pollen::desktop::recovery
