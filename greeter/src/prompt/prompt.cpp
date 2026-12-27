#include "prompt/prompt.h"

#include "auth/pam_protocol.h"
#include "auth/policy.h"
#include "auth/session_user.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "lock/lock_surface.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <glib.h>
#include <optional>
#include <unistd.h>
#include <utility>

namespace greeter {
  namespace {
    // The picker is a child of the lock card, not an xdg popup. Follow the card's width on rotation.
    class PickerMenu final : public ContextMenuControl {
    public:
      PickerMenu() : ContextMenuControl(ContextMenuVariant::Picker) {}

    private:
      LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
        if (constraints.hasExactWidth() && width() != constraints.maxWidth) {
          setMenuWidth(constraints.maxWidth);
        }
        return Node::doMeasure(renderer, constraints);
      }
    };

    // PAM messages can use the host locale; never hand invalid or unbounded text to the renderer.
    std::string_view displayText(std::string_view text) {
      text = text.substr(0, 512);
      if (text.empty()) {
        return {};
      }
      const char* end = nullptr;
      g_utf8_validate(text.data(), static_cast<gssize>(text.size()), &end);
      return StringUtils::trimView(text.substr(0, static_cast<std::size_t>(end - text.data())));
    }
  } // namespace

  Prompt::Prompt(Mode mode, WaylandConnection& wayland, RenderContext& render, const SessionPreferences& preferences)
      : m_wayland(wayland), m_detachedRenderer(render, 1), m_mode(mode),
        m_auth(
            mode == Mode::Lock || std::getenv(pam::kLoginSocket)
                ? Auth{std::in_place_type<PamClient>, std::bind_front(&Prompt::message, this)}
                : Auth{std::in_place_type<GreetdClient>, std::bind_front(&Prompt::message, this)}
        ),
        m_preferences(preferences) {
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
    Input::setValidateKeyMatcher([](auto key, auto mods) { return !mods && KeySymbol::isEnter(key); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* area) {
      if (area && m_surface) {
        m_surface->card().requestScrollIntoView(area, Style::spaceSm);
      }
    });

    m_detached = ui::flex(FlexDirection::Vertical, {.out = &m_root, .align = FlexAlign::Stretch});
    m_root->addChild(
        ui::flex(FlexDirection::Vertical, {.out = &m_form, .align = FlexAlign::Stretch, .gap = Style::spaceSm})
    );
    if (mode == Mode::Login) {
      buildSelectors();
    } else {
      auto owner = sessionUser();
      m_form->addChild(
          ui::label(
              {.text = owner.empty() ? std::to_string(getuid()) : owner,
               .font = {.size = Style::fontSizeHeader, .weight = FontWeight::SemiBold},
               .maxLines = 1,
               .textAlign = TextAlign::Center}
          )
      );
    }
    m_form->addChild(ui::label({.out = &m_notice, .maxLines = 3, .textAlign = TextAlign::Center, .visible = false}));
    m_form->addChild(
        ui::label(
            {.out = &m_question, .font = {.weight = FontWeight::Medium}, .maxLines = 3, .textAlign = TextAlign::Center}
        )
    );
    m_form->addChild(
        ui::input(
            {.out = &m_answer,
             .controlHeight = Style::controlHeightLg,
             .passwordMode = true,
             .surfaceRole = ColorRole::Surface,
             .onSubmit = [this](const auto&) { submit(); }}
        )
    );
    m_form->addChild(ui::label({.out = &m_scan, .maxLines = 3, .textAlign = TextAlign::Center, .visible = false}));
    m_form->addChild(
        ui::label(
            {.out = &m_caps,
             .text = i18n::tr("greeter.caps-lock"),
             .font = {.weight = FontWeight::SemiBold},
             .textAlign = TextAlign::Center}
        )
    );
    m_form->addChild(
        ui::row(
            {.gap = Style::spaceSm},
            ui::button(
                {.out = &m_cancel,
                 .text = i18n::tr("greeter.cancel"),
                 .variant = ButtonVariant::Outline,
                 .flexGrow = 1,
                 .onClick = [this] { cancel(); }}
            ),
            ui::button({.out = &m_submit, .variant = ButtonVariant::Primary, .flexGrow = 2, .onClick = [this] {
                          submit();
                        }})
        )
    );
    m_form->addChild(
        ui::label(
            {.out = &m_layout, .font = {.size = Style::fontSizeCaption}, .maxLines = 1, .textAlign = TextAlign::Center}
        )
    );
    indicators();
    refresh();
  }

  void Prompt::updateActive(bool active) {
    if (!active) {
      if (m_stage == Stage::Waiting || m_stage == Stage::Question) {
        cancel();
      }
      return;
    }
    if (!std::exchange(m_initial, false)) {
      return;
    }
    if (m_mode == Mode::Lock
        || (m_account < m_accounts.size()
            && std::holds_alternative<PamClient>(m_auth)
            && pam::installed(pam::kLoginFingerprint))) {
      submit();
    }
  }

  Prompt::~Prompt() {
    m_answer->setValue({});
    attach(nullptr);
  }

  PollSource& Prompt::auth() {
    return std::visit([](auto& client) -> PollSource& { return client; }, m_auth);
  }

  void Prompt::attach(LockSurface* surface) {
    if (m_surface == surface) {
      return;
    }
    // Move the actual input subtree. Never extract a password to repopulate another output.
    m_dispatcher.pointerLeave();
    m_dispatcher.setSceneRoot(nullptr);
    if (m_surface) {
      m_detached = m_surface->card().content()->removeChild(m_root);
    }
    m_surface = surface;
    if (!surface) {
      m_root->rebindRenderer(m_detachedRenderer);
      return;
    }
    m_root->rebindRenderer(surface->renderTarget().renderer());
    surface->card().content()->addChild(std::move(m_detached));
    m_dispatcher.setSceneRoot(&surface->card());
    surface->wake();
    indicators();
    focus();
  }

  void Prompt::buildSelectors() {
    m_accounts = users();
    m_sessions = sessions();
    selectSession();
    m_form->addChild(
        ui::button(
            {.out = &m_accountButton,
             .glyph = "chevron-down",
             .variant = ButtonVariant::Outline,
             .visible = !m_accounts.empty(),
             .onClick = [this] { open(Picker::Account); }}
        )
    );
    m_form->addChild(
        ui::input(
            {.out = &m_username,
             .placeholder = i18n::tr("greeter.username"),
             .surfaceRole = ColorRole::Surface,
             .onSubmit = [this](const auto&) { submit(); }}
        )
    );
    m_form->addChild(
        ui::button(
            {.out = &m_sessionButton,
             .glyph = "chevron-down",
             .variant = ButtonVariant::Outline,
             .visible = !m_sessions.empty(),
             .onClick = [this] { open(Picker::Session); }}
        )
    );
    m_root->addChild(
        ui::flex(
            FlexDirection::Vertical,
            {.out = &m_choices, .align = FlexAlign::Stretch, .gap = Style::spaceSm, .visible = false}
        )
    );
    m_choices->addChild(
        ui::label({.out = &m_heading, .font = {.weight = FontWeight::SemiBold}, .textAlign = TextAlign::Center})
    );
    auto menu = std::make_unique<PickerMenu>();
    m_menu = menu.get();
    m_menu->setCompact(false);
    m_menu->setBodyText(true);
    m_menu->setOnActivate([this](const auto& entry) { choose(static_cast<std::size_t>(entry.id)); });
    m_choices->addChild(std::move(menu));
    m_choices->addChild(
        ui::button({.text = i18n::tr("greeter.back"), .variant = ButtonVariant::Outline, .onClick = [this] {
                      cancel();
                    }})
    );
  }

  void Prompt::selectSession() {
    const auto uid = m_account < m_accounts.size() ? std::optional{m_accounts[m_account].uid} : std::nullopt;
    m_session = m_preferences.select(m_sessions, uid);
  }

  void Prompt::open(Picker picker) {
    if (m_stage == Stage::Starting || m_stage == Stage::Done) {
      return;
    }
    // Do not let a pending success start the old session while choosing its replacement.
    cancel();
    m_picker = picker;
    m_form->setVisible(false);
    m_choices->setVisible(true);
    m_dispatcher.setFocus(nullptr);
    const bool account = picker == Picker::Account;
    m_heading->setText(i18n::tr(account ? "greeter.choose-account" : "greeter.choose-session"));
    const auto count = account ? m_accounts.size() + 1 : m_sessions.size();
    const auto selected = account ? m_account : m_session;
    std::vector<ContextMenuControlEntry> entries;
    entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      entries.push_back(
          {.id = static_cast<std::int32_t>(i),
           .label = !account            ? m_sessions[i].name
               : i == m_accounts.size() ? i18n::tr("greeter.other-user")
                                        : m_accounts[i].name,
           .radio = true,
           .toggleState = selected == i ? 1 : 0}
      );
    }
    m_menu->setMaxVisible(count);
    m_menu->setEntries(std::move(entries));
    m_menu->setMenuWidth(m_surface->card().contentViewportWidth());
    m_menu->layout(m_surface->renderTarget().renderer());
    revealChoice();
  }

  void Prompt::revealChoice() {
    const auto index = m_menu->highlightedIndex();
    if (index < m_menu->children().size()) {
      m_surface->card().requestScrollIntoView(m_menu->children()[index].get());
    }
  }

  void Prompt::choose(std::size_t index) {
    if (m_picker == Picker::Account && m_account != index) {
      m_account = index;
      m_username->setValue({});
      selectSession();
    } else if (m_picker == Picker::Session) {
      m_session = index;
    }
    m_picker = Picker::None;
    m_initial = true;
    refresh();
  }

  void Prompt::indicators() {
    const auto layout = m_wayland.currentKeyboardLayoutName();
    m_layout->setText(layout);
    m_layout->setVisible(!layout.empty());
    m_caps->setVisible(m_wayland.keyboardLockKeysState().capsLock);
  }

  void Prompt::focus() {
    if (!m_surface) {
      return;
    }
    if (m_picker != Picker::None) {
      revealChoice();
    } else if (m_stage == Stage::Question) {
      m_dispatcher.setFocus(m_answer->inputArea());
    } else if (m_username && m_username->visible() && m_username->enabled()) {
      m_dispatcher.setFocus(m_username->inputArea());
    } else {
      m_dispatcher.setFocus(m_submit->inputArea());
    }
  }

  void Prompt::refresh() {
    m_wayland.stopKeyRepeat();
    const bool waiting = m_stage == Stage::Waiting;
    const bool question = m_stage == Stage::Question;
    const bool starting = m_stage == Stage::Starting;
    const bool login = m_mode == Mode::Login;
    const bool unavailable = login && m_sessions.empty();
    if (login) {
      const bool manual = m_account == m_accounts.size();
      m_form->setVisible(m_picker == Picker::None);
      m_choices->setVisible(m_picker != Picker::None);
      m_accountButton->setText(
          i18n::tr("greeter.account", "name", manual ? i18n::tr("greeter.other-user") : m_accounts[m_account].name)
      );
      m_accountButton->setEnabled(!starting);
      m_username->setVisible(manual);
      m_username->setEnabled(!waiting && !question && !starting && !unavailable);
      m_sessionButton->setEnabled(!starting);
      if (unavailable) {
        status(i18n::tr("greeter.no-session"), true);
      } else {
        m_sessionButton->setText(i18n::tr("greeter.session", "name", m_sessions[m_session].name));
      }
    }
    m_question->setVisible(question);
    m_answer->setVisible(question);
    m_answer->setEnabled(question);
    m_cancel->setVisible(waiting || question);
    m_submit->setEnabled(!waiting && !starting && !unavailable);
    m_submit->setText(
        i18n::tr(
            starting                       ? "greeter.starting"
                : waiting                  ? "greeter.busy"
                : m_stage == Stage::Failed ? "greeter.retry"
                : !login                   ? "greeter.unlock"
                : question                 ? "greeter.login"
                                           : "greeter.continue"
        )
    );
    focus();
  }

  void Prompt::syncStart() {
    if (m_stage != Stage::Starting && std::visit([](const auto& client) { return client.starting(); }, m_auth)) {
      m_answer->setValue({});
      m_scan->setVisible(false);
      m_stage = Stage::Starting;
      refresh();
    }
  }

  void Prompt::status(std::string_view text, bool error) {
    m_notice->setColor(colorSpecFromRole(error ? ColorRole::Error : ColorRole::OnSurface));
    m_notice->setText(text);
    m_notice->setVisible(!text.empty());
  }

  void Prompt::message(Message kind, std::string_view text) {
    switch (kind) {
    case Message::ScanInfo:
    case Message::ScanError:
      // A scan retry must not steal focus or reset a partially typed password.
      text = displayText(text);
      m_scan->setColor(colorSpecFromRole(kind == Message::ScanError ? ColorRole::Error : ColorRole::OnSurface));
      m_scan->setText(text);
      m_scan->setVisible(!text.empty());
      return;
    case Message::Secret:
    case Message::Visible:
      m_answer->setValue({});
      m_answer->setPasswordMode(kind == Message::Secret);
      text = displayText(text);
      m_question->setText(
          text.empty() ? i18n::tr(kind == Message::Secret ? "greeter.password" : "greeter.response") : text
      );
      m_stage = Stage::Question;
      activity();
      break;
    case Message::Info:
    case Message::Error: {
      const auto clean = displayText(text);
      if (!clean.empty()) {
        if (m_notice->visible()) {
          auto combined = m_notice->text();
          combined += '\n';
          combined += clean;
          status(displayText(combined), kind == Message::Error);
        } else {
          status(clean, kind == Message::Error);
        }
      }
      return;
    }
    case Message::Failed:
      m_scan->setVisible(false);
      m_answerTimeout.stop();
      m_answer->setValue({});
      m_stage = Stage::Failed;
      status(i18n::tr(m_mode == Mode::Lock ? "greeter.unlock-failed" : "greeter.login-failed"), true);
      break;
    case Message::Success:
      m_answer->setValue({});
      if (m_mode == Mode::Login
          && m_account < m_accounts.size()
          && !m_preferences.remember(m_accounts[m_account].uid, m_sessions[m_session].id)) {
        logWarn("Could not save the greeter session preference");
      }
      m_stage = Stage::Done;
      return;
    }
    refresh();
  }

  void Prompt::submit() {
    const bool answer = m_stage == Stage::Question;
    if (!m_submit->enabled() || m_picker != Picker::None || complete()) {
      return;
    }
    ++m_revision;
    m_answerTimeout.stop();
    status({});
    bool accepted;
    if (answer) {
      accepted = std::visit([this](auto& client) { return client.answer(m_answer->value()); }, m_auth);
      m_answer->setValue({});
    } else if (m_mode == Mode::Lock) {
      accepted = std::get<PamClient>(m_auth).start(pam::installed(pam::kUnlockFingerprint));
    } else {
      const auto& username = m_account == m_accounts.size() ? m_username->value() : m_accounts[m_account].name;
      if (username.empty()) {
        status(i18n::tr("greeter.missing-username"), true);
        focus();
        return;
      }
      if (auto* pam = std::get_if<PamClient>(&m_auth)) {
        accepted = pam->login(username, m_sessions[m_session].id);
      } else {
        accepted = std::get<GreetdClient>(m_auth).start(username, m_sessions[m_session]);
      }
    }
    if (!accepted) {
      message(Message::Failed, {});
      return;
    }
    m_stage = Stage::Waiting;
    refresh();
  }

  void Prompt::cancel() {
    if (m_stage == Stage::Starting || complete()) {
      return;
    }
    ++m_revision;
    m_answerTimeout.stop();
    m_answer->setValue({});
    std::visit([](auto& client) { client.cancel(); }, m_auth);
    m_initial = false;
    m_scan->setVisible(false);
    m_stage = Stage::Ready;
    m_picker = Picker::None;
    status({});
    refresh();
  }

  void Prompt::activity() {
    if (m_stage != Stage::Question) {
      return;
    }
    if (auto* pam = std::get_if<PamClient>(&m_auth)) {
      pam->activity();
    } else {
      m_answerTimeout.start(std::chrono::seconds(60), [this] {
        std::get<GreetdClient>(m_auth).cancel();
        message(Message::Failed, {});
      });
    }
  }

  void Prompt::keyboard(const KeyboardEvent& event) {
    // Accept the locally composed character, never the dead-key preview or an external IME.
    if (!event.pressed || event.preedit || complete() || m_stage == Stage::Starting) {
      return;
    }
    const auto key = event.sym;
    if (KeySymbol::isEscape(key)) {
      if (m_username && m_stage == Stage::Ready && m_picker == Picker::None) {
        m_username->setValue({});
      }
      cancel();
      return;
    }
    if (m_picker != Picker::None) {
      if (KeySymbol::isEnterOrSpace(key)) {
        m_menu->activateHighlighted();
      } else if (KeySymbol::isTab(key)) {
        cancel();
      } else if (KeySymbol::isUp(key) || KeySymbol::isDown(key)) {
        m_menu->moveHighlight(KeySymbol::isUp(key) ? -1 : 1);
        revealChoice();
      } else if (KeySymbol::isHome(key) || KeySymbol::isEnd(key)) {
        m_menu->setHighlightedIndex(KeySymbol::isHome(key) ? 0 : m_menu->entryCount() - 1);
        revealChoice();
      }
      return;
    }
    activity();
    if (KeySymbol::isTab(key) || KeySymbol::isUp(key) || KeySymbol::isDown(key)) {
      m_dispatcher.cycleTabFocus(
          KeySymbol::isUp(key) || (event.modifiers & KeyMod::Shift) || key == XKB_KEY_ISO_Left_Tab
      );
      return;
    }
    if (!m_dispatcher.focusedArea()) {
      focus();
    }
    m_dispatcher.keyEvent(key, event.utf32, event.modifiers, true);
  }

  void Prompt::pointer(const PointerEvent& e) {
    if (complete() || m_stage == Stage::Starting) {
      return;
    }
    const auto x = static_cast<float>(e.sx), y = static_cast<float>(e.sy);
    switch (e.type) {
    case PointerEvent::Type::Enter:
      m_dispatcher.pointerEnter(x, y, e.serial);
      break;
    case PointerEvent::Type::Leave:
      m_dispatcher.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_dispatcher.pointerMotion(x, y, e.serial);
      break;
    case PointerEvent::Type::Button:
      if (e.pressed) {
        activity();
        if (m_picker != Picker::None && !m_surface->card().containsScenePoint(x, y)) {
          cancel();
          return;
        }
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      m_dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
  }
} // namespace greeter
