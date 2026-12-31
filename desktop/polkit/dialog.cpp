#include "polkit/dialog.h"

#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/palette.h"
#include "render/codecs/codecs.h"
#include "render/core/texture_manager.h"
#include "theme/generator/palette_generator.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/controls/spinner.h"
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
      if (ipc::applyPromptAppearance(socket, deadline)) {
        return;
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
      : Panel(connection, kPanel, ipc::fonts::defaultSize), m_challenge(challenge), m_respond(std::move(respond)) {
    loadAppearance();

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
            ui::column(
                {.align = FlexAlign::Stretch,
                 .justify = FlexJustify::Center,
                 .gap = Style::spaceSm,
                 .minHeight = Style::controlHeightLg},
                ui::row(
                    {.out = &m_status, .align = FlexAlign::Center, .gap = Style::spaceMd},
                    ui::spinner({.out = &m_spinner, .spinnerSize = 18.F}),
                    ui::label({.out = &m_notice, .font = {.size = 14.F}, .maxLines = 4, .flexGrow = 1.F})
                ),
                ui::input(
                    {.out = &m_answer,
                     .controlHeight = Style::controlHeightLg,
                     .passwordMode = true,
                     .surfaceRole = ColorRole::Surface,
                     .visible = false,
                     .onSubmit = [this](const auto&) { submit(); }}
                )
            )
        ),
        ui::row(
            {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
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
    show(std::move(root), nullptr, kPanel.width);
    refresh();
  }

  Dialog::~Dialog() { m_answer->setValue({}); }

  void Dialog::close() {
    m_cancelled = true;
    m_answer->setValue({});
  }

  void Dialog::refresh() {
    const bool ready = m_challenge.question.has_value();
    const bool waiting = !ready && !m_challenge.error;
    const bool newQuestion = ready && !m_answer->visible();
    if (!ready && (m_input.focusedArea() == m_answer->inputArea() || m_input.focusedArea() == m_confirm->inputArea())) {
      m_input.setFocus(nullptr);
    }
    m_answer->setVisible(ready);
    m_answer->setEnabled(ready);
    m_confirm->setVisible(ready);
    m_confirm->setEnabled(ready);
    if (const auto& question = m_challenge.question) {
      m_answer->setPasswordMode(!question->echo);
      m_answer->setPlaceholder(question->text);
    } else {
      m_answer->setValue({});
    }
    if (newQuestion) {
      m_input.setFocus(m_answer->inputArea());
    }
    m_status->setVisible(waiting || !m_challenge.notice.empty());
    m_spinner->setVisible(waiting);
    if (waiting) {
      m_spinner->start();
    } else {
      m_spinner->stop();
    }
    m_notice->setColor(colorSpecFromRole(m_challenge.error ? ColorRole::Error : ColorRole::OnSurface));
    m_notice->setText(waiting && m_challenge.notice.empty() ? i18n::tr("polkit.waiting") : m_challenge.notice);
    surface().requestLayout();
  }

  void Dialog::submit() {
    if (m_cancelled) {
      return;
    }
    if (m_challenge.question) {
      m_respond(m_answer->value().c_str());
      m_answer->setValue({});
    }
    refresh();
  }

  void Dialog::keyboard(const KeyboardEvent& event) {
    if (!m_cancelled) {
      Panel::keyboard(event);
    }
  }
} // namespace pollen::desktop::polkit
