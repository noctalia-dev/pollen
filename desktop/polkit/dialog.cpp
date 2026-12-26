#include "polkit/dialog.h"

#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/palette.h"
#include "render/codecs/codecs.h"
#include "render/core/texture_manager.h"
#include "theme/generator/palette_generator.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "wayland/wayland_connection.h"

#include <chrono>
#include <filesystem>
#include <utility>

namespace pollen::desktop::polkit {
  namespace {
    const LayerSurfaceConfig kPanel{
        .nameSpace = "pollen-polkit",
        .layer = LayerShellLayer::Overlay,
        .width = 448,
        .height = 300,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
    };

    void loadAppearance() {
      const auto socket = ipc::socketPath();
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
      const auto themeName = ipc::iconTheme(socket, deadline);
      IconResolver::setThemeName(themeName ? themeName->get<std::string>() : std::string{});
      const auto settings = ipc::lockAppearance(socket, deadline);
      Style::setCornerRadiusScale(settings ? settings->cornerRadiusScale : 1.F);
      if (auto reply = ipc::themePalette(socket, deadline)) {
        if (auto colors = ipc::parsePalette(*reply)) {
          setResolvedThemeLight(reply->at(ipc::kPaletteLight).get<bool>());
          setPalette(*colors);
          return;
        }
      }
      // A Desktop crash must not prevent authentication.
      if (const auto* colors = theme::findBuiltinPalette("Pollen")) {
        setResolvedThemeLight(false);
        setPalette(theme::mapGeneratedPaletteMode(theme::expandBuiltinPalette(*colors).dark));
      }
    }
    std::unique_ptr<Node> requestIcon(Renderer& renderer, const Challenge& challenge) {
      IconResolver resolver;
      const auto icon =
          resolver.resolveAppIcon({.appId = challenge.program, .windowIcon = challenge.icon, .fallbackIcon = {}}, 64);
      std::error_code ec;
      if (!icon.empty() && std::filesystem::is_regular_file(icon.icon.path, ec)) {
        if (auto pixels = codecs::loadImageFile(icon.icon.path, 64)) {
          auto image = ui::image({.fit = ImageFit::Contain, .width = 32.F, .height = 32.F});
          if (image->setSourceRaw(
                  renderer, pixels->rgba.data(), pixels->rgba.size(), pixels->width, pixels->height, 0,
                  PixmapFormat::RGBA, true
              )) {
            return image;
          }
        }
      }
      return ui::glyph({.glyph = "lock", .glyphSize = 24.F, .color = colorSpecFromRole(ColorRole::Primary)});
    }
  } // namespace

  Dialog::Dialog(WaylandConnection& connection, const Challenge& challenge, std::function<void(const char*)> respond)
      : Panel(connection, kPanel), m_challenge(challenge), m_respond(std::move(respond)) {
    loadAppearance();
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
    Input::setValidateKeyMatcher([](auto key, auto mods) { return !mods && KeySymbol::isEnter(key); });

    const auto secondary = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    auto root = ui::column(
        {.align = FlexAlign::Stretch,
         .justify = FlexJustify::Center,
         .gap = 16.F,
         .padding = 24.F,
         .fill = m_connection.materials() ? clearColorSpec() : colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusXl},
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd}, requestIcon(initialRenderer(), challenge),
            ui::label(
                {.text = i18n::tr("polkit.title"),
                 .font = {.size = 19.F, .weight = FontWeight::Bold},
                 .color = colorSpecFromRole(ColorRole::OnSurface),
                 .maxLines = 2,
                 .flexGrow = 1.F}
            )
        ),
        ui::label({.text = challenge.message, .font = {.size = 14.F}, .maxLines = 6}),
        ui::column(
            {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
            ui::row(
                {.align = FlexAlign::Center, .gap = Style::spaceMd},
                ui::label({.text = i18n::tr("polkit.account"), .color = secondary, .flexGrow = 1.F}),
                ui::label({.text = challenge.account, .font = {.weight = FontWeight::SemiBold}, .maxLines = 1})
            ),
            ui::input(
                {.out = &m_answer,
                 .controlHeight = Style::controlHeightLg,
                 .passwordMode = true,
                 .surfaceRole = ColorRole::Surface,
                 .onSubmit = [this](const auto&) { submit(); }}
            )
        ),
        ui::row(
            {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
            ui::label({.out = &m_notice, .font = {.size = 13.F}, .maxLines = 3, .flexGrow = 1.F, .visible = false}),
            ui::button(
                {.text = i18n::tr("common.actions.cancel"),
                 .controlHeight = 36.F,
                 .variant = ButtonVariant::Outline,
                 .onClick = [this] { close(); }}
            ),
            ui::button(
                {.out = &m_confirm,
                 .text = i18n::tr("polkit.authenticate"),
                 .controlHeight = 36.F,
                 .variant = ButtonVariant::Primary,
                 .onClick = [this] { submit(); }}
            )
        )
    );
    show(std::move(root), m_answer->inputArea(), kPanel.width);
    refresh();
  }

  Dialog::~Dialog() { m_answer->setValue({}); }

  void Dialog::close() {
    m_cancelled = true;
    m_answer->setValue({});
  }

  void Dialog::refresh() {
    const bool ready = !m_challenge.question.empty();
    m_answer->setEnabled(ready);
    m_answer->setPasswordMode(!m_challenge.echo);
    m_answer->setPlaceholder(m_challenge.question);
    m_notice->setVisible(!m_challenge.notice.empty());
    m_notice->setColor(colorSpecFromRole(m_challenge.failed ? ColorRole::Error : ColorRole::OnSurfaceVariant));
    m_notice->setText(m_challenge.notice);
    m_confirm->setEnabled(ready);
    if (ready) {
      m_input.setFocus(m_answer->inputArea());
    }
    surface().requestLayout();
  }

  void Dialog::submit() {
    if (m_cancelled) {
      return;
    }
    if (!m_challenge.question.empty()) {
      m_respond(m_answer->value().c_str());
      m_answer->setValue({});
    }
    refresh();
  }

  void Dialog::keyboard(const KeyboardEvent& event) {
    if (!event.pressed || event.preedit || m_cancelled) {
      return;
    }
    if (KeySymbol::isEscape(event.sym)) {
      if (!event.repeat) {
        close();
      }
    } else if (KeySymbol::isTab(event.sym)) {
      m_input.cycleTabFocus((event.modifiers & KeyMod::Shift) != 0 || event.sym == XKB_KEY_ISO_Left_Tab);
    } else if (!event.repeat || !KeySymbol::isEnter(event.sym)) {
      m_input.keyEvent(event.sym, event.utf32, event.modifiers, true);
    }
  }
} // namespace pollen::desktop::polkit
