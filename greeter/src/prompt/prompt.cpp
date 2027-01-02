#include "prompt/prompt.h"

#include "auth/policy.h"
#include "auth/session_user.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "lock/lock_surface.h"
#include "login/pointer.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/image.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <functional>
#include <glib.h>
#include <optional>
#include <unistd.h>
#include <utility>

namespace greeter {
  namespace {
    std::unique_ptr<Flex> avatar(float size, Image*& image, Glyph*& fallback) {
      auto frame = ui::row(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = selectionFill(),
           .styleRadius = size / 2,
           .width = size,
           .height = size},
          ui::glyph(
              {.out = &fallback,
               .glyph = "user",
               .glyphSize = size * 0.55F,
               .color = colorSpecFromRole(ColorRole::Primary)}
          ),
          ui::image(
              {.out = &image,
               .fit = ImageFit::Cover,
               .styleRadius = size / 2,
               .width = size,
               .height = size,
               .participatesInLayout = false}
          )
      );
      image->setAsyncReadyCallback([image, fallback] { fallback->setVisible(!image->hasImage()); });
      return frame;
    }

    void setAvatar(Renderer& renderer, Image* image, Glyph* fallback, const std::string& path) {
      if (path == image->sourcePath()) {
        return;
      }
      fallback->setVisible(!image->setSourceFile(
          renderer, path, {.targetSize = static_cast<int>(image->width()), .centerSquareCrop = true}
      ));
    }

    std::unique_ptr<Image> sessionImage(float size, Image** out = nullptr) {
      return ui::image({.out = out, .fit = ImageFit::Contain, .width = size, .height = size});
    }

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

  Prompt::Prompt(
      Mode mode, WaylandConnection& wayland, RenderContext& render, const SessionPreferences& preferences,
      LoginPointer& pointer
  )
      : m_wayland(wayland), m_detachedRenderer(render, 1), m_mode(mode),
        m_faceEnabled(pam::installed(mode == Mode::Lock ? pam::kUnlockFace : pam::kLoginFace)),
        m_auth(std::bind_front(&Prompt::message, this)), m_preferences(preferences) {
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
    Input::setValidateKeyMatcher([](auto key, auto mods) { return !mods && KeySymbol::isEnter(key); });
    m_dispatcher.setCursorShapeCallback([&pointer](auto serial, auto shape) { pointer.setShape(serial, shape); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* area) {
      if (area && m_surface) {
        m_surface->card().requestScrollIntoView(area, Style::spaceSm);
      }
    });

    if (m_mode == Mode::Login) {
      m_accounts = users();
      m_sessions = sessions();
      IconResolver icons;
      for (auto& session : m_sessions) {
        const auto& key = session.icon.empty() ? session.id : session.icon;
        // Session launch arguments keep the original Icon value. Only the UI resolves artwork.
        session.icon = key.starts_with('/') || !key.contains('/') ? icons.resolve(key, 32) : "";
      }
      selectSession();
    }
    m_detached = buildForm(m_live);
    if (m_live.username) {
      m_live.username->setOnChange([this](const auto&) { syncDisplays(); });
      m_live.answer->setOnChange([this](const auto&) {
        if (enteringPassword()) {
          // A key can arrive in the same dispatch as account selection. Only
          // an explicit submission may offer this password to PAM.
          m_autoStart = AutoStart::None;
          m_password.edited();
        }
      });
    }
    indicators();
    refresh();
  }

  std::unique_ptr<Node> Prompt::buildForm(Form& view) {
    auto root = ui::flex(FlexDirection::Vertical, {.out = &view.root, .align = FlexAlign::Stretch});
    view.root->addChild(
        ui::flex(FlexDirection::Vertical, {.out = &view.form, .align = FlexAlign::Stretch, .gap = Style::spaceMd})
    );
    auto header = ui::row(
        {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .wrap = true, .gap = Style::spaceSm}
    );
    buildAccount(view, *header);
    if (m_mode == Mode::Login) {
      buildSession(view, *header);
    }
    view.form->addChild(std::move(header));
    if (m_mode == Mode::Login) {
      buildSelectors(view);
    }
    view.form->addChild(
        ui::label({.out = &view.notice, .maxLines = 3, .textAlign = TextAlign::Center, .visible = false})
    );
    view.form->addChild(ui::label({.out = &view.question, .font = {.weight = FontWeight::Medium}, .maxLines = 3}));
    view.form->addChild(
        ui::input(
            {.out = &view.answer,
             .controlHeight = Style::controlHeightLg,
             .passwordMode = true,
             .surfaceRole = ColorRole::Surface,
             .onSubmit = [this](const auto&) { submit(); }}
        )
    );
    view.form->addChild(
        ui::label({.out = &view.scan, .maxLines = 3, .textAlign = TextAlign::Center, .visible = false})
    );
    if (m_faceEnabled) {
      view.form->addChild(
          ui::label({.out = &view.face, .maxLines = 3, .textAlign = TextAlign::Center, .visible = false})
      );
    }
    view.form->addChild(
        ui::label(
            {.out = &view.caps,
             .text = i18n::tr("greeter.caps-lock"),
             .font = {.weight = FontWeight::SemiBold},
             .textAlign = TextAlign::Center}
        )
    );
    view.form->addChild(
        ui::row(
            {.gap = Style::spaceSm},
            ui::button(
                {.out = &view.cancel,
                 .text = i18n::tr("greeter.cancel"),
                 .variant = ButtonVariant::Ghost,
                 .paddingH = Style::spaceLg,
                 .onClick = [this] { cancel(); }}
            ),
            ui::button(
                {.out = &view.submit,
                 .font = TextFont{.weight = FontWeight::SemiBold},
                 .variant = ButtonVariant::Primary,
                 .flexGrow = 1,
                 .onClick = [this] { submit(); }}
            )
        )
    );
    return root;
  }

  bool Prompt::enteringPassword() const {
    return m_mode == Mode::Login
        && m_account < m_accounts.size()
        && !m_sessions.empty()
        && (m_stage == Stage::Ready || m_stage == Stage::Opening || m_stage == Stage::Failed);
  }

  bool Prompt::expirePassword() {
    if ((!enteringPassword() && m_stage != Stage::SubmittingPassword)
        || m_live.answer->value().empty()
        || !m_password.expired()) {
      return false;
    }
    m_live.answer->setValue({});
    if (m_stage == Stage::SubmittingPassword) {
      m_stage = Stage::Waiting;
    }
    return true;
  }

  void Prompt::resume() {
    if (m_faceEnabled && !complete()) {
      cancel();
      m_autoStart = AutoStart::OnWake;
    }
  }

  void Prompt::updateActive(bool active) {
    if (!active) {
      if (m_stage == Stage::Opening
          || m_stage == Stage::Waiting
          || m_stage == Stage::SubmittingPassword
          || m_stage == Stage::Question) {
        cancel();
        if (m_mode == Mode::Lock) {
          m_autoStart = AutoStart::OnWake;
        } else if (m_faceEnabled && enteringPassword()) {
          m_autoStart = AutoStart::OnInput;
        }
      } else if (enteringPassword() && !m_live.answer->value().empty()) {
        m_live.answer->setValue({});
      } else if (
          m_mode == Mode::Lock
          && (m_autoStart == AutoStart::OnInput || (m_faceEnabled && m_autoStart == AutoStart::None))
      ) {
        m_autoStart = AutoStart::OnWake;
      }
      return;
    }
    expirePassword();
    if (m_autoStart != AutoStart::OnFocus && m_autoStart != AutoStart::OnWake) {
      return;
    }
    if (m_mode == Mode::Lock) {
      submit();
    } else if (m_account == m_accounts.size() || m_sessions.empty()) {
      m_autoStart = AutoStart::None;
    } else if (pam::installed(pam::kLoginFingerprint) || (m_faceEnabled && m_autoStart == AutoStart::OnWake)) {
      submit();
    } else {
      // The greeter can sit at boot indefinitely. Start the PAM timeout only
      // when the user returns unless the fingerprint reader needs it now.
      m_autoStart = m_faceEnabled ? AutoStart::OnInput : AutoStart::None;
    }
  }

  Prompt::~Prompt() {
    m_live.answer->setValue({});
    attach(nullptr);
  }

  void Prompt::addDisplay(LockSurface& surface) {
    auto [it, added] = m_displays.try_emplace(&surface);
    if (!added) {
      return;
    }
    auto& view = it->second;
    surface.card().content()->addChild(buildForm(view));
    view.root->setVisible(&surface != m_surface);
    updateIndicators(view);
    refreshForm(view);
    if (m_picker != Picker::None) {
      showPicker(view);
    }
  }

  void Prompt::removeDisplay(LockSurface& surface) {
    m_displays.erase(&surface);
    if (&surface == m_surface) {
      attach(nullptr);
    }
  }

  void Prompt::attach(LockSurface* surface) {
    if (m_surface == surface) {
      return;
    }
    // Move the actual input subtree. Never extract a password to repopulate another output.
    m_dispatcher.pointerLeave();
    m_dispatcher.setSceneRoot(nullptr);
    if (m_surface) {
      m_detached = m_surface->card().content()->removeChild(m_live.root);
      if (m_displays.contains(m_surface)) {
        m_surface->wake();
      }
    }
    for (auto& [display, view] : m_displays) {
      view.root->setVisible(display != surface);
    }
    m_surface = surface;
    if (!surface) {
      m_live.root->rebindRenderer(m_detachedRenderer);
      return;
    }
    m_live.root->rebindRenderer(surface->renderTarget().renderer());
    surface->card().content()->addChild(std::move(m_detached));
    m_dispatcher.setSceneRoot(&surface->card());
    surface->wake();
    indicators();
    focus();
  }

  void Prompt::buildAccount(Form& view, Flex& top) {
    const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    Glyph* keyboard = nullptr;
    Glyph* chevron = nullptr;
    auto header = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceMd, .paddingV = Style::spaceXs, .styleRadius = Style::radiusLg},
        avatar(40.F, view.avatar, view.avatarFallback),
        ui::column(
            {.align = FlexAlign::Stretch, .gap = Style::spaceXs},
            ui::row(
                {.align = FlexAlign::Center, .gap = Style::spaceXs},
                ui::label(
                    {.out = &view.accountName,
                     .font = {.size = Style::fontSizeTitle, .weight = FontWeight::SemiBold},
                     .maxWidth = 172.F,
                     .maxLines = 1}
                ),
                ui::glyph(
                    {.out = &chevron,
                     .glyph = "chevron-down",
                     .glyphSize = Style::baseGlyphSize,
                     .visible = !m_accounts.empty()}
                )
            ),
            ui::row(
                {.out = &view.layoutRow, .align = FlexAlign::Center, .gap = Style::spaceXs},
                ui::glyph({.out = &keyboard, .glyph = "keyboard", .glyphSize = Style::baseGlyphSize, .color = muted}),
                ui::label(
                    {.out = &view.layout,
                     .font = {.size = Style::fontSizeCaption},
                     .color = muted,
                     .maxWidth = 172.F,
                     .maxLines = 3}
                )
            )
        )
    );
    if (m_accounts.empty()) {
      if (m_mode == Mode::Lock) {
        const auto owner = sessionUser();
        view.accountName->setText(owner.empty() ? std::to_string(getuid()) : owner);
        setAvatar(m_detachedRenderer, view.avatar, view.avatarFallback, publicAvatar(owner));
      }
      top.addChild(std::move(header));
      return;
    }

    auto button = ui::actionItem(
        std::move(header), [this] { open(Picker::Account); },
        {.style = {},
         .parts = {
             {view.accountName},
             {keyboard, ColorRole::OnSurfaceVariant},
             {view.layout, ColorRole::OnSurfaceVariant},
             {chevron, ColorRole::OnSurfaceVariant}
         }}
    );
    view.accountButton = button.get();
    top.addChild(std::move(button));
  }

  void Prompt::buildSession(Form& view, Flex& top) {
    Glyph* chevron = nullptr;

    auto row = ui::row(
        {.align = FlexAlign::Center,
         .gap = Style::spaceSm,
         .paddingH = Style::spaceMd,
         .styleRadius = Style::radiusMd,
         .minHeight = Style::controlHeightSm},
        sessionImage(18.F, &view.sessionIcon),
        ui::label({.out = &view.sessionName, .font = {.weight = FontWeight::Medium}, .maxWidth = 156.F, .maxLines = 1}),
        ui::glyph({.out = &chevron, .glyph = "chevron-down", .glyphSize = Style::baseGlyphSize})
    );
    auto button = ui::actionItem(
        std::move(row), [this] { open(Picker::Session); },
        {.style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerHigh)},
         .parts = {{view.sessionName}, {chevron, ColorRole::OnSurfaceVariant}}}
    );
    view.sessionButton = button.get();
    button->setVisible(!m_sessions.empty());
    top.addChild(std::move(button));
  }

  void Prompt::buildSelectors(Form& view) {
    view.form->addChild(
        ui::input(
            {.out = &view.username,
             .placeholder = i18n::tr("greeter.username"),
             .surfaceRole = ColorRole::Surface,
             .onSubmit = [this](const auto&) { submit(); }}
        )
    );
    view.root->addChild(
        ui::flex(
            FlexDirection::Vertical,
            {.out = &view.choices, .align = FlexAlign::Stretch, .gap = Style::spaceSm, .visible = false}
        )
    );
    view.choices->addChild(
        ui::label({.out = &view.heading, .font = {.weight = FontWeight::SemiBold}, .textAlign = TextAlign::Center})
    );
    auto menu = std::make_unique<PickerMenu>();
    view.menu = menu.get();
    view.menu->setCompact(false);
    view.menu->setBodyText(true);
    view.menu->setOnActivate([this](const auto& entry) { choose(static_cast<std::size_t>(entry.id)); });
    view.choices->addChild(ui::scrollView({.out = &view.list, .viewportPaddingV = 0.F}));
    view.list->content()->setAlign(FlexAlign::Stretch);
    view.list->content()->addChild(std::move(menu));
    view.choices->addChild(
        ui::button(
            {.text = i18n::tr("greeter.back"),
             .glyph = "arrow-left",
             .variant = ButtonVariant::Ghost,
             .onClick = [this] { cancel(); }}
        )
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
    m_dispatcher.setFocus(nullptr);
    showPicker(m_live);
    for (auto& [surface, view] : m_displays) {
      showPicker(view);
    }
    m_live.menu->setMenuWidth(m_surface->card().contentViewportWidth());
    m_live.menu->layout(m_surface->renderTarget().renderer());
    revealChoice();
  }

  void Prompt::showPicker(Form& view) {
    view.form->setVisible(false);
    view.choices->setVisible(true);
    const bool account = m_picker == Picker::Account;
    view.heading->setText(i18n::tr(account ? "greeter.choose-account" : "greeter.choose-session"));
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
           .toggleState = selected == i ? 1 : 0,
           .leadingVisual = [this, i, account](Renderer& renderer, float size) -> std::unique_ptr<Node> {
             if (account) {
               Image* image = nullptr;
               Glyph* fallback = nullptr;
               auto frame = avatar(size, image, fallback);
               if (i < m_accounts.size()) {
                 setAvatar(renderer, image, fallback, m_accounts[i].avatar);
               }
               return frame;
             }
             auto icon = sessionImage(size);
             icon->setSourceFile(renderer, m_sessions[i].icon, {.targetSize = static_cast<int>(size)});
             return icon;
           }}
      );
    }
    // Keep Back reachable when the list is longer than the prompt.
    view.list->setMaxHeight(ContextMenuControl::preferredHeight(entries, 4, 1.F, false));
    view.list->requestScrollToOffset(0);
    view.menu->setMaxVisible(count);
    view.menu->setEntries(std::move(entries));
  }

  void Prompt::revealChoice() {
    const auto index = m_live.menu->highlightedIndex();
    if (index < m_live.menu->children().size()) {
      m_live.list->requestScrollIntoView(m_live.menu->children()[index].get(), Style::spaceSm);
      m_surface->card().requestScrollIntoView(m_live.list);
    }
  }

  void Prompt::choose(std::size_t index) {
    if (m_picker == Picker::Account && m_account != index) {
      m_account = index;
      m_live.username->setValue({});
      selectSession();
    } else if (m_picker == Picker::Session) {
      m_session = index;
    }
    m_picker = Picker::None;
    // Choosing an account or session is deliberate input. Initial focus after
    // logout must never turn on the camera by itself.
    m_autoStart = AutoStart::OnWake;
    refresh();
  }

  void Prompt::indicators() {
    updateIndicators(m_live);
    for (auto& [surface, view] : m_displays) {
      updateIndicators(view);
    }
  }

  void Prompt::updateIndicators(Form& view) {
    const auto layout = m_wayland.currentKeyboardLayoutName();
    view.layout->setText(layout);
    view.layoutRow->setVisible(!layout.empty());
    view.caps->setVisible(m_wayland.keyboardLockKeysState().capsLock);
  }

  void Prompt::focus() {
    if (!m_surface) {
      return;
    }
    if (m_picker != Picker::None) {
      revealChoice();
    } else if (m_live.answer->enabled()) {
      m_dispatcher.setFocus(m_live.answer->inputArea());
    } else if (m_live.username && m_live.username->visible() && m_live.username->enabled()) {
      m_dispatcher.setFocus(m_live.username->inputArea());
    } else {
      m_dispatcher.setFocus(m_live.submit->inputArea());
    }
  }

  void Prompt::refresh() {
    m_wayland.stopKeyRepeat();
    if (m_mode == Mode::Login && m_sessions.empty()) {
      status(i18n::tr("greeter.no-session"), true);
    }
    refreshForm(m_live);
    syncDisplays();
    focus();
  }

  void Prompt::syncDisplays() {
    for (auto& [surface, view] : m_displays) {
      refreshForm(view);
    }
  }

  void Prompt::refreshForm(Form& view) {
    if (&view != &m_live) {
      // Copy public details only. Even visible PAM responses belong to the focused output.
      view.question->setText(m_live.question->text());
      if (view.username && view.username->value() != m_live.username->value()) {
        view.username->setValue(m_live.username->value());
      }
      view.notice->setColor(m_live.notice->color());
      view.notice->setText(m_live.notice->text());
      view.notice->setVisible(m_live.notice->visible());
      view.scan->setColor(m_live.scan->color());
      view.scan->setText(m_live.scan->text());
      view.scan->setVisible(m_live.scan->visible());
      if (view.face) {
        view.face->setColor(m_live.face->color());
        view.face->setText(m_live.face->text());
        view.face->setVisible(m_live.face->visible());
      }
    }
    const bool waiting = m_stage == Stage::Waiting || m_stage == Stage::SubmittingPassword;
    const bool question = m_stage == Stage::Question;
    const bool starting = m_stage == Stage::Starting;
    const bool login = m_mode == Mode::Login;
    const bool unavailable = login && m_sessions.empty();
    if (login) {
      const bool manual = m_account == m_accounts.size();
      view.form->setVisible(m_picker == Picker::None);
      view.choices->setVisible(m_picker != Picker::None);
      view.accountName->setText(manual ? i18n::tr("greeter.other-user") : m_accounts[m_account].name);
      setAvatar(m_detachedRenderer, view.avatar, view.avatarFallback, manual ? "" : m_accounts[m_account].avatar);
      if (view.accountButton) {
        view.accountButton->setEnabled(!starting);
      }
      view.username->setVisible(manual);
      view.username->setEnabled(!waiting && !question && !starting && !unavailable);
      view.sessionButton->setEnabled(!starting);
      if (!unavailable) {
        const auto& selected = m_sessions[m_session];
        view.sessionName->setText(selected.name);
        view.sessionIcon->setVisible(!selected.icon.empty());
        if (view.sessionIcon->sourcePath() != selected.icon) {
          view.sessionIcon->setSourceFile(m_detachedRenderer, selected.icon, {.targetSize = 18});
        }
      }
    }
    const auto password = i18n::tr("greeter.password");
    const bool initial = enteringPassword();
    if (initial) {
      view.answer->setPasswordMode(true);
    }
    const bool passwordPrompt =
        initial || (question && (view.question->text() == password || view.question->text() == password + ":"));
    view.question->setVisible(question && !passwordPrompt);
    view.answer->setPlaceholder(passwordPrompt ? password : "");
    view.answer->setVisible(initial || question);
    view.answer->setEnabled(initial || question);
    view.cancel->setVisible(waiting || question || m_stage == Stage::Opening);
    view.submit->setEnabled(!waiting && !starting && !unavailable);
    view.submit->setText(
        i18n::tr(
            starting                       ? "greeter.starting"
                : waiting                  ? "greeter.busy"
                : initial                  ? "greeter.login"
                : m_stage == Stage::Failed ? "greeter.retry"
                : !login                   ? "greeter.unlock"
                : question                 ? "greeter.login"
                                           : "greeter.continue"
        )
    );
  }

  void Prompt::syncStart() {
    if (m_stage != Stage::Starting && m_auth.starting()) {
      m_live.answer->setValue({});
      m_live.scan->setVisible(false);
      if (m_live.face) {
        m_live.face->setVisible(false);
      }
      m_stage = Stage::Starting;
      refresh();
    }
  }

  void Prompt::status(std::string_view text, bool error) {
    m_live.notice->setColor(colorSpecFromRole(error ? ColorRole::Error : ColorRole::OnSurface));
    m_live.notice->setText(text);
    m_live.notice->setVisible(!text.empty());
    syncDisplays();
  }

  void Prompt::message(Message kind, std::string_view text) {
    switch (kind) {
    case Message::ScanInfo:
    case Message::ScanError:
    case Message::FaceInfo:
    case Message::FaceError: {
      // A scan retry must not steal focus or reset a partially typed password.
      auto* line = kind == Message::FaceInfo || kind == Message::FaceError ? m_live.face : m_live.scan;
      if (!line) {
        return;
      }
      const bool error = kind == Message::ScanError || kind == Message::FaceError;
      text = displayText(text);
      line->setColor(colorSpecFromRole(error ? ColorRole::Error : ColorRole::OnSurface));
      line->setText(text);
      line->setVisible(!text.empty());
      syncDisplays();
      return;
    }
    case Message::Secret:
    case Message::Visible:
      if ((m_stage == Stage::Opening || m_stage == Stage::SubmittingPassword)
          && !m_password.expired()
          && LoginPassword::matches(kind, text, i18n::tr("greeter.password"))) {
        if (m_stage == Stage::SubmittingPassword) {
          m_stage = Stage::Waiting;
          if (!sendAnswer()) {
            message(Message::Failed, {});
          }
          return;
        }
        // Keep the keystroke that woke the camera, but never submit it automatically.
      } else {
        m_live.answer->setValue({});
      }
      m_live.answer->setPasswordMode(kind == Message::Secret);
      text = displayText(text);
      m_live.question->setText(
          text.empty() ? i18n::tr(kind == Message::Secret ? "greeter.password" : "greeter.response") : text
      );
      m_stage = Stage::Question;
      m_auth.activity();
      break;
    case Message::Info:
    case Message::Error: {
      const auto clean = displayText(text);
      if (!clean.empty()) {
        if (m_live.notice->visible()) {
          auto combined = m_live.notice->text();
          combined += '\n';
          combined += clean;
          status(displayText(combined), kind == Message::Error);
        } else {
          status(clean, kind == Message::Error);
        }
      }
      return;
    }
    case Message::Expired:
      if (m_mode == Mode::Lock || (m_faceEnabled && m_account < m_accounts.size())) {
        // Avoid starting new helpers every minute while the user is away.
        cancel();
        m_autoStart = AutoStart::OnInput;
        return;
      }
      [[fallthrough]];
    case Message::Failed:
      m_live.scan->setVisible(false);
      if (m_live.face) {
        m_live.face->setVisible(false);
      }
      m_live.answer->setValue({});
      m_stage = Stage::Failed;
      status(i18n::tr(m_mode == Mode::Lock ? "greeter.unlock-failed" : "greeter.login-failed"), true);
      break;
    case Message::Success:
      m_live.answer->setValue({});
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

  bool Prompt::sendAnswer() {
    const bool accepted = m_auth.answer(m_live.answer->value());
    m_live.answer->setValue({});
    return accepted;
  }

  void Prompt::submit() {
    const bool answer = m_stage == Stage::Question;
    const bool fresh = m_autoStart == AutoStart::OnFocus;
    if (!m_live.submit->enabled() || m_picker != Picker::None || complete() || expirePassword()) {
      return;
    }
    // Enter may have just woken the camera while a fingerprint reader was
    // already active. Do not send an empty password and end the attempt.
    if (answer
        && m_mode == Mode::Login
        && m_live.face
        && m_live.face->visible()
        && m_live.answer->value().empty()
        && !m_live.question->visible()) {
      return;
    }
    m_autoStart = AutoStart::None;
    ++m_revision;
    status({});
    const bool password = enteringPassword() && !m_live.answer->value().empty();
    if (m_stage == Stage::Opening) {
      if (password) {
        m_stage = Stage::SubmittingPassword;
        refresh();
      }
      return;
    }
    const bool opening = enteringPassword() && !password && m_faceEnabled;
    bool accepted;
    if (answer) {
      accepted = sendAnswer();
    } else if (m_mode == Mode::Lock) {
      accepted = m_auth.start(pam::installed(pam::kUnlockFingerprint));
    } else {
      const auto& username = m_account == m_accounts.size() ? m_live.username->value() : m_accounts[m_account].name;
      if (username.empty()) {
        status(i18n::tr("greeter.missing-username"), true);
        focus();
        return;
      }
      accepted = m_auth.login(username, m_sessions[m_session].id);
    }
    if (!accepted) {
      message(Message::Failed, {});
      return;
    }
    m_stage = password ? Stage::SubmittingPassword : opening ? Stage::Opening : Stage::Waiting;
    if (!fresh && !answer && !password) {
      startFace();
    }
    refresh();
  }

  void Prompt::cancel() {
    if (m_stage == Stage::Starting || complete()) {
      return;
    }
    ++m_revision;
    m_live.answer->setValue({});
    m_auth.cancel();
    m_autoStart = AutoStart::None;
    m_live.scan->setVisible(false);
    if (m_live.face) {
      m_live.face->setVisible(false);
    }
    m_stage = Stage::Ready;
    m_picker = Picker::None;
    status({});
    refresh();
  }

  void Prompt::keyboard(const KeyboardEvent& event) {
    // Accept the locally composed character, never the dead-key preview or an external IME.
    if (!event.pressed || event.preedit || complete() || m_stage == Stage::Starting) {
      return;
    }
    const auto key = event.sym;
    if (KeySymbol::isEscape(key)) {
      if (m_live.username && m_stage == Stage::Ready && m_picker == Picker::None) {
        m_live.username->setValue({});
      }
      cancel();
      return;
    }
    if (m_picker != Picker::None) {
      if (KeySymbol::isEnterOrSpace(key)) {
        m_live.menu->activateHighlighted();
      } else if (KeySymbol::isTab(key)) {
        cancel();
      } else if (KeySymbol::isUp(key) || KeySymbol::isDown(key)) {
        m_live.menu->moveHighlight(KeySymbol::isUp(key) ? -1 : 1);
        revealChoice();
      } else if (KeySymbol::isHome(key) || KeySymbol::isEnd(key)) {
        m_live.menu->setHighlightedIndex(KeySymbol::isHome(key) ? 0 : m_live.menu->entryCount() - 1);
        revealChoice();
      }
      return;
    }
    if (expirePassword() && KeySymbol::isEnter(key)) {
      return;
    }
    if (m_faceEnabled && !event.repeat && wake()) {
      return;
    }
    m_auth.activity();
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

  void Prompt::startFace() {
    if (m_faceEnabled && m_auth.startFace()) {
      ++m_revision;
      message(Message::FaceInfo, i18n::tr("greeter.face-scan"));
    }
  }

  bool Prompt::wake() {
    if (m_mode == Mode::Login && m_faceEnabled && m_autoStart != AutoStart::None && enteringPassword()) {
      // Input and initial focus can arrive in the same Wayland dispatch.
      m_autoStart = AutoStart::OnInput;
    }
    if (m_autoStart == AutoStart::OnInput) {
      // Login keeps the editable password field while PAM opens. An unlock
      // must consume the event before it can answer a new question.
      submit();
      return m_mode == Mode::Lock;
    }
    startFace();
    return false;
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
        const bool cancelling = m_live.cancel->visible() && m_live.cancel->containsScenePoint(x, y);
        const bool picking = (m_live.accountButton && m_live.accountButton->containsScenePoint(x, y))
            || (m_live.sessionButton && m_live.sessionButton->containsScenePoint(x, y));
        if (!cancelling && !picking && wake()) {
          return;
        }
        m_auth.activity();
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
