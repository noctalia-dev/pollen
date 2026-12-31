#include "dialog.h"

#include "agent.h"
#include "core/files/resource_paths.h"
#include "core/input/key_symbols.h"
#include "core/timer_manager.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/palette.h"
#include "prompt/loop.h"
#include "prompt/panel.h"
#include "secret.h"
#include "ui/builders.h"
#include "umbriel-ipc/event_poll_source.h"
#include "wayland/layer_shell.h"
#include "wayland/wayland_connection.h"

#include <cstdlib>
#include <fstream>
#include <optional>

namespace pollen::pinentry {
  namespace {
    namespace ipc = desktop::ipc;
    namespace wm = umbriel::ipc;

    constexpr float kInset = 24.F;
    constexpr float kDescriptionHeight = 180.F;

    const LayerSurfaceConfig kPanel{
        .nameSpace = "pinentry-pollen",
        .layer = LayerShellLayer::Overlay,
        .width = 496,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
    };
    const float kContentWidth = static_cast<float>(kPanel.width) - 2.F * kInset;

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
      Dialog(WaylandConnection& connection, const Request& request, Prompt prompt, Agent& agent)
          : Panel(connection, kPanel, ipc::fonts::defaultSize), m_request(request), m_agent(agent) {
        const auto primary = colorSpecFromRole(ColorRole::Primary);
        auto root = ui::column(
            {.align = FlexAlign::Stretch,
             .gap = 16.F,
             .padding = kInset,
             .fill = connection.materials() ? clearColorSpec() : colorSpecFromRole(ColorRole::Surface),
             .styleRadius = Style::radiusXl},
            ui::row(
                {.align = FlexAlign::Center, .gap = Style::spaceMd},
                ui::glyph(
                    {.glyph = prompt == Prompt::Message ? "info-circle" : "key", .glyphSize = 24.F, .color = primary}
                ),
                ui::label(
                    {.text = request.title.empty() ? i18n::tr("pinentry.title") : request.title,
                     .font = {.size = 19.F, .weight = FontWeight::Bold},
                     .maxLines = 2,
                     .flexGrow = 1.F}
                )
            )
        );
        if (!request.description.empty()) {
          addDescription(*root);
        }
        if (prompt == Prompt::Passphrase) {
          addPassphrase(*root);
        }

        auto buttons = ui::row({.justify = FlexJustify::End, .wrap = true, .gap = Style::spaceSm});
        Button* cancel = nullptr;
        Button* accept = nullptr;
        if (prompt != Prompt::Message) {
          buttons->addChild(
              ui::button(
                  {.out = &cancel,
                   .text = request.cancel.empty() ? i18n::tr("pinentry.cancel") : request.cancel,
                   .controlHeight = 36.F,
                   .variant = ButtonVariant::Outline,
                   .onClick = [this] { close(); }}
              )
          );
        }
        if (prompt == Prompt::Confirmation && !request.decline.empty()) {
          buttons->addChild(
              ui::button(
                  {.text = request.decline,
                   .controlHeight = 36.F,
                   .variant = ButtonVariant::Outline,
                   .onClick = [this] { m_state = State::Declined; }}
              )
          );
        }
        buttons->addChild(
            ui::button(
                {.out = &accept,
                 .text = request.confirm.empty() ? i18n::tr("pinentry.confirm") : request.confirm,
                 .controlHeight = 36.F,
                 .variant = ButtonVariant::Primary,
                 .onClick = [this] { submit(); }}
            )
        );
        root->addChild(std::move(buttons));
        // Confirmations start on Cancel even if the agent suggests --focus=ok.
        InputArea* focus = m_field ? m_field->inputArea() : (cancel ? cancel : accept)->inputArea();
        show(std::move(root), focus, kPanel.width);
        connection.setKeyboardFocusCallback([this](wl_surface* target, bool entered) {
          if (!entered && target == surface().wlSurface()) {
            close();
          }
        });
      }

      ~Dialog() override {
        m_connection.setKeyboardFocusCallback({});
        // Dispatch pointer leave while the hint timer is still alive.
        m_input.setSceneRoot(nullptr);
        clearFields();
      }

      bool pending() {
        if (m_state == State::Accepted) {
          // Finish reading the outstanding inquiry before sending the final GETPIN response.
          return m_agent.checking();
        }
        if (m_state != State::Pending) {
          return false;
        }
        if (m_quality && !m_agent.checking()) {
          const auto score = m_agent.takeScore();
          if (m_changed) {
            if (!m_delay.active()) {
              m_changed = false;
              if (!m_passphrase.value().empty()) {
                m_agent.checkQuality(m_passphrase.value());
              }
            }
          } else if (score) {
            m_quality->setProgress(static_cast<float>(std::abs(*score)) / 100.F);
            m_quality->setFill(colorSpecFromRole(*score < 0 ? ColorRole::Error : ColorRole::Primary));
          }
        }
        return !m_agent.disconnected();
      }

      gpg_error_t finish() const {
        if (m_state == State::Declined) {
          return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_NOT_CONFIRMED);
        }
        if (m_state != State::Accepted || m_agent.checking()) {
          return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_CANCELED);
        }
        return m_field ? m_agent.sendSecret(m_passphrase.value(), m_repeat != nullptr) : 0;
      }

    private:
      void addDescription(Flex& root) {
        // Keep the entire request readable before the user decides whether to approve it.
        auto text = ui::label({.text = m_request.description, .maxWidth = kContentWidth, .maxLines = 0});
        text->measure(initialRenderer());
        if (text->height() <= kDescriptionHeight) {
          root.addChild(std::move(text));
          return;
        }
        auto scroll = ui::scrollView(
            {.out = &m_description,
             .scrollbarVisible = true,
             .viewportPaddingH = 0.F,
             .viewportPaddingV = 0.F,
             .height = kDescriptionHeight}
        );
        scroll->content()->setAlign(FlexAlign::Stretch);
        scroll->content()->addChild(std::move(text));
        root.addChild(std::move(scroll));
      }

      void addPassphrase(Flex& root) {
        // Do not install a clipboard or a text input service for this process.
        auto fields = ui::column(
            {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
            ui::label(
                {.text = m_request.prompt.empty() ? i18n::tr("pinentry.prompt") : m_request.prompt,
                 .font = {.weight = FontWeight::SemiBold},
                 .maxLines = 2}
            ),
            ui::input(
                {.out = &m_field,
                 .controlHeight = Style::controlHeightLg,
                 .surfaceRole = ColorRole::Surface,
                 .onChange =
                     [this](const auto&) {
                       if (m_quality) {
                         m_changed = true;
                         m_delay.start(std::chrono::milliseconds(100), [] {});
                         if (m_passphrase.value().empty()) {
                           m_quality->setProgress(0.F);
                         }
                       }
                       updateMatch();
                     },
                 .onSubmit =
                     [this](const auto&) {
                       if (m_repeat) {
                         m_input.setFocus(m_repeat->inputArea());
                       } else {
                         submit();
                       }
                     },
                 .configure = [this](Input& input) { input.setPasswordStorage(m_passphrase); }}
            )
        );
        if (m_request.quality) {
          addQuality(*fields);
        }
        if (!m_request.error.empty()) {
          fields->addChild(
              ui::label({.text = m_request.error, .color = colorSpecFromRole(ColorRole::Error), .maxLines = 3})
          );
        }
        root.addChild(std::move(fields));
        if (m_request.repeat) {
          root.addChild(
              ui::column(
                  {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                  ui::row(
                      {.align = FlexAlign::Center, .gap = Style::spaceSm},
                      ui::label(
                          {.text = m_request.repeat->empty() ? i18n::tr("pinentry.repeat") : *m_request.repeat,
                           .font = {.weight = FontWeight::SemiBold},
                           .maxLines = 2}
                      ),
                      ui::label(
                          {.out = &m_notice,
                           .font = {.size = 13.F},
                           .maxLines = 3,
                           .textAlign = TextAlign::End,
                           .flexGrow = 1.F,
                           .visible = false}
                      )
                  ),
                  ui::input(
                      {.out = &m_repeat,
                       .controlHeight = Style::controlHeightLg,
                       .surfaceRole = ColorRole::Surface,
                       .onChange = [this](const auto&) { updateMatch(); },
                       .onSubmit = [this](const auto&) { submit(); },
                       .configure = [this](Input& input) { input.setPasswordStorage(m_verification); }}
                  )
              )
          );
        }
      }

      void addQuality(Flex& fields) {
        auto label = ui::label(
            {.text = m_request.quality->empty() ? i18n::tr("pinentry.quality") : *m_request.quality,
             .font = {.size = 13.F},
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
             .maxWidth = 210.F,
             .maxLines = 2}
        );
        auto row = ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd}, std::move(label),
            ui::progressBar(
                {.out = &m_quality, .styleRadius = Style::radiusSm, .progress = 0.F, .height = 6.F, .flexGrow = 1.F}
            )
        );
        if (!m_request.qualityHint.empty()) {
          // Keep the agent's hint on this surface. Standalone prompts have no desktop tooltip service.
          auto hint = ui::column(
              {.padding = Style::spaceSm,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
               .styleRadius = Style::radiusSm,
               .border = colorSpecFromRole(ColorRole::OutlineVariant),
               .participatesInLayout = false},
              ui::label(
                  {.text = m_request.qualityHint,
                   .font = {.size = Style::fontSizeCaption},
                   .maxWidth = kContentWidth - 2.F * Style::spaceSm,
                   .maxLines = 5}
              )
          );
          hint->layout(initialRenderer());
          hint->setPosition(0.F, -hint->height() - Style::spaceSm);
          hint->setHitTestVisible(false);
          hint->setVisible(false);
          m_hint = hint.get();
          row->addChild(std::move(hint));
          row->addChild(
              ui::inputArea(
                  {.width = kContentWidth,
                   .height = 18.F,
                   .participatesInLayout = false,
                   .onLeave = [this] { hideHint(); },
                   // The panel can open directly under a stationary pointer.
                   .onMotion =
                       [this](const auto&) {
                         m_hintTimer.start(std::chrono::milliseconds(500), [this] { m_hint->setVisible(true); });
                       }}
              )
          );
        }
        fields.addChild(std::move(row));
      }

      void hideHint() {
        m_hintTimer.stop();
        m_hint->setVisible(false);
      }

      void updateMatch(bool submitting = false) {
        if (!m_repeat) {
          return;
        }
        const bool same = m_passphrase.value() == m_verification.value();
        const bool invalid = submitting && !same;
        m_repeat->setInvalid(invalid);
        m_notice->setVisible(invalid || (same && !m_verification.value().empty()));
        if (invalid) {
          m_notice->setColor(colorSpecFromRole(ColorRole::Error));
          m_notice->setText(m_request.repeatError.empty() ? i18n::tr("pinentry.mismatch") : m_request.repeatError);
        } else if (same) {
          m_notice->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
          m_notice->setText(m_request.repeatOk.empty() ? i18n::tr("pinentry.match") : m_request.repeatOk);
        }
      }

      void submit() {
        if (m_state != State::Pending) {
          return;
        }
        if (m_repeat && m_passphrase.value() != m_verification.value()) {
          updateMatch(true);
          m_input.setFocus(m_repeat->inputArea());
          m_repeat->selectAll();
          return;
        }
        m_state = State::Accepted;
      }

      void clearFields() {
        if (m_field) {
          m_field->setValue({});
        }
        if (m_repeat) {
          m_repeat->setValue({});
        }
      }
      void close() override {
        m_state = State::Cancelled;
        clearFields();
      }
      void keyboard(const KeyboardEvent& event) override {
        if (m_connection.lastKeyboardSurface() != surface().wlSurface()) {
          return;
        }
        if (m_hint && event.pressed) {
          hideHint();
        }
        if (m_description
            && event.pressed
            && !event.preedit
            && !event.modifiers
            && (KeySymbol::isPageDown(event.sym) || KeySymbol::isPageUp(event.sym))) {
          m_description->scrollBy((KeySymbol::isPageDown(event.sym) ? 1.F : -1.F) * kDescriptionHeight * .9F);
          return;
        }
        if (m_state == State::Pending) {
          Panel::keyboard(event);
        } else if (event.pressed && KeySymbol::isEscape(event.sym)) {
          close();
        }
      }

      enum class State { Pending, Accepted, Declined, Cancelled };
      const Request& m_request;
      Agent& m_agent;
      State m_state = State::Pending;
      ScrollView* m_description = nullptr;
      Secret m_passphrase;
      Secret m_verification;
      Input* m_field = nullptr;
      Input* m_repeat = nullptr;
      Label* m_notice = nullptr;
      ProgressBar* m_quality = nullptr;
      Flex* m_hint = nullptr;
      Timer m_delay;
      Timer m_hintTimer;
      bool m_changed = false;
    };
  } // namespace

  gpg_error_t ask(const Request& request, Prompt prompt, Agent& agent) {
    WaylandConnection connection;
    if (!connection.connect()
        || !connection.compositor()
        || !connection.seat()
        || connection.outputs().empty()
        || !connection.extension<LayerShell>().manager()) {
      return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_NO_PIN_ENTRY);
    }
    i18n::Service::instance().init();
    Style::setRtl(i18n::Service::instance().rtl());
    loadAppearance();

    bool expired = false;
    Timer timer;
    if (request.timeout.count()) {
      timer.start(request.timeout, [&] { expired = true; });
    }
    std::optional<Dialog> dialog;
    bool completed = false;
    enum class Access { Waiting, Granted, Cancelled };
    auto access = connection.materials() ? Access::Waiting : Access::Granted;
    auto run = [&](PollSource* source) {
      prompt::run(
          connection,
          [&] {
            if (expired
                || agent.disconnected()
                || access == Access::Cancelled
                || connection.outputs().empty()
                || !connection.seat()) {
              return false;
            }
            if (access == Access::Granted && !dialog) {
              dialog.emplace(connection, request, prompt, agent);
            }
            // The loop can also return on a broken Wayland connection, even after submission.
            completed = dialog && !dialog->pending();
            return !completed;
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
    if (!completed || agent.disconnected()) {
      return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, GPG_ERR_CANCELED);
    }
    return dialog->finish();
  }
} // namespace pollen::pinentry
