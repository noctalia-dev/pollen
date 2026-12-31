#include "dialog.h"

#include "core/files/resource_paths.h"
#include "core/timer_manager.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/palette.h"
#include "prompt/loop.h"
#include "prompt/panel.h"
#include "ui/builders.h"
#include "umbriel-ipc/event_poll_source.h"
#include "wayland/layer_shell.h"
#include "wayland/wayland_connection.h"

#include <fstream>
#include <glib-unix.h>
#include <optional>
#include <unistd.h>

namespace pollen::pinentry {
  namespace {
    namespace ipc = desktop::ipc;
    namespace wm = umbriel::ipc;

    const LayerSurfaceConfig kPanel{
        .nameSpace = "pinentry-pollen",
        .layer = LayerShellLayer::Overlay,
        .width = 496,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
    };

    void loadAppearance() {
      const auto socket = ipc::socketPath();
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
      const auto appearance = ipc::lockAppearance(socket, deadline);
      Style::setCornerRadiusScale(appearance ? appearance->cornerRadiusScale : 1.F);
      if (auto reply = ipc::themePalette(socket, deadline)) {
        if (auto colors = ipc::parsePalette(*reply)) {
          setResolvedThemeLight(reply->at(ipc::kPaletteLight).get<bool>());
          setPalette(*colors);
          return;
        }
      }
      std::ifstream colors(paths::assetPath("pollen.json"));
      setResolvedThemeLight(false);
      setPalette(ipc::loadPalette(nlohmann::json::parse(colors), false));
    }

    class Dialog final : public prompt::Panel {
    public:
      Dialog(WaylandConnection& connection, const Request& request)
          : Panel(connection, kPanel, ipc::fonts::defaultSize) {
        // Do not install a clipboard or a text input service for this process.
        auto root = ui::column(
            {.align = FlexAlign::Stretch,
             .gap = 16.F,
             .padding = 24.F,
             .fill = connection.materials() ? clearColorSpec() : colorSpecFromRole(ColorRole::Surface),
             .styleRadius = Style::radiusXl},
            ui::row(
                {.align = FlexAlign::Center, .gap = Style::spaceMd},
                ui::glyph({.glyph = "key", .glyphSize = 24.F, .color = colorSpecFromRole(ColorRole::Primary)}),
                ui::label(
                    {.text = request.title.empty() ? i18n::tr("pinentry.title") : request.title,
                     .font = {.size = 19.F, .weight = FontWeight::Bold},
                     .maxLines = 2,
                     .flexGrow = 1.F}
                )
            ),
            ui::label({.text = request.description, .maxLines = 8, .visible = !request.description.empty()}),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                ui::label(
                    {.text = request.prompt.empty() ? i18n::tr("pinentry.prompt") : request.prompt,
                     .font = {.weight = FontWeight::SemiBold},
                     .maxLines = 2}
                ),
                ui::input(
                    {.out = &m_field,
                     .controlHeight = Style::controlHeightLg,
                     .passwordMode = true,
                     .surfaceRole = ColorRole::Surface,
                     .onSubmit = [this](const auto&) { submit(); }}
                ),
                ui::label(
                    {.text = request.error,
                     .color = colorSpecFromRole(ColorRole::Error),
                     .maxLines = 3,
                     .visible = !request.error.empty()}
                )
            ),
            ui::row(
                {.justify = FlexJustify::End, .gap = Style::spaceSm},
                ui::button(
                    {.text = request.cancel.empty() ? i18n::tr("pinentry.cancel") : request.cancel,
                     .controlHeight = 36.F,
                     .variant = ButtonVariant::Outline,
                     .onClick = [this] { close(); }}
                ),
                ui::button(
                    {.text = request.confirm.empty() ? i18n::tr("pinentry.confirm") : request.confirm,
                     .controlHeight = 36.F,
                     .variant = ButtonVariant::Primary,
                     .onClick = [this] { submit(); }}
                )
            )
        );
        show(std::move(root), m_field->inputArea(), kPanel.width);
        connection.setKeyboardFocusCallback([this](wl_surface* target, bool entered) {
          if (!entered && target == surface().wlSurface()) {
            close();
          }
        });
      }

      ~Dialog() override {
        m_connection.setKeyboardFocusCallback({});
        m_field->setValue({});
      }

      bool pending() const { return m_state == State::Pending; }
      gpg_error_t finish(const Reply& reply) const {
        return m_state == State::Accepted ? reply(m_field->value())
                                          : gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_CANCELED);
      }

    private:
      void submit() {
        if (pending()) {
          m_state = State::Accepted;
        }
      }
      void close() override {
        m_state = State::Cancelled;
        m_field->setValue({});
      }
      void keyboard(const KeyboardEvent& event) override {
        if (pending()) {
          Panel::keyboard(event);
        }
      }

      enum class State { Pending, Accepted, Cancelled };
      State m_state = State::Pending;
      Input* m_field = nullptr;
    };

    // The agent can disappear while the prompt owns the keyboard. Leave the pipe contents to libassuan.
    struct AgentWatch {
      bool disconnected = false;
      guint source = g_unix_fd_add(
          STDIN_FILENO, static_cast<GIOCondition>(G_IO_HUP | G_IO_ERR | G_IO_NVAL),
          [](int, GIOCondition, gpointer data) -> gboolean {
            static_cast<AgentWatch*>(data)->disconnected = true;
            return G_SOURCE_CONTINUE;
          },
          this
      );
      ~AgentWatch() { g_source_remove(source); }
    };
  } // namespace

  gpg_error_t ask(const Request& request, const Reply& reply) {
    WaylandConnection connection;
    if (!connection.connect() || !connection.extension<LayerShell>().manager()) {
      return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_NO_PIN_ENTRY);
    }
    i18n::Service::instance().init();
    Style::setRtl(i18n::Service::instance().rtl());
    loadAppearance();

    AgentWatch agent;
    bool expired = false;
    Timer timer;
    if (request.timeout.count()) {
      timer.start(request.timeout, [&] { expired = true; });
    }
    std::optional<Dialog> dialog;
    enum class Access { Waiting, Granted, Cancelled };
    auto access = connection.materials() ? Access::Waiting : Access::Granted;
    auto run = [&](PollSource* source) {
      prompt::run(
          connection,
          [&] {
            if (expired || agent.disconnected || access == Access::Cancelled) {
              return false;
            }
            if (access == Access::Granted && !dialog) {
              dialog.emplace(connection, request);
            }
            return !dialog || dialog->pending();
          },
          source
      );
    };
    if (access == Access::Waiting) {
      // Wait for Umbriel's initial snapshot. A lock or lost subscription cancels this request permanently.
      auto locks = wm::subscribeLock([&](std::optional<wm::LockSnapshot> state) {
        if (access != Access::Cancelled) {
          access = state && state->state == wm::LockState::Unlocked ? Access::Granted : Access::Cancelled;
        }
      });
      if (locks.fd() < 0) {
        return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_NO_PIN_ENTRY);
      }
      wm::EventPollSource source(locks);
      run(&source);
    } else {
      run(nullptr);
    }
    if (expired) {
      return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_TIMEOUT);
    }
    if (access != Access::Granted || agent.disconnected || !dialog) {
      return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_CANCELED);
    }
    return dialog->finish(reply);
  }
} // namespace pollen::pinentry
