#include "welcome/window.h"

#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "render/render_context.h"
#include "ui/scroll_into_view.h"
#include "ui/ui_parts.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <array>
#include <chrono>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  using namespace parts;
  WelcomeWindow::WelcomeWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)), m_surface(wayland),
        m_dropdown(wayland, render), m_dialogs({
                                         .dispatcher = m_dispatcher,
                                         .closeDropdown = [this] { m_dropdown.closeSelectDropdown(); },
                                         .requestLayout = [this] { m_surface.requestLayout(); },
                                         .draftClosed = [] {},
                                     }) {}

  WelcomeWindow::~WelcomeWindow() {
    m_wayland.setKeyboardEventCallback({});
    m_wayland.setPointerEventCallback({});
    m_wayland.setKeyboardFocusCallback({});
    m_dialogs.detach();
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setSceneRoot(nullptr);
    m_dispatcher.setTextInputContext(nullptr, nullptr);
    m_surface.setSceneRoot(nullptr);
  }

  bool WelcomeWindow::open() {
    load();
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setDebugName("pollen-welcome");
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setScaleChangedCallback([this](auto) { rebuild(); });
    m_surface.setPrepareFrameCallback([this](bool, bool layout) { prepare(layout); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focus) {
      if (focus && InputDispatcher::keyboardModality()) {
        if (auto* scroll = findEnclosingScrollView(focus)) {
          scroll->requestScrollIntoView(focus);
          m_surface.requestLayout();
        }
      }
    });
    m_wayland.setPointerEventCallback([this](const PointerEvent& event) {
      if (!dropdownPointer(m_dropdown, event) && event.surface == m_surface.wlSurface()) {
        dispatchPointer(m_dispatcher, event);
      }
    });
    m_wayland.setKeyboardEventCallback([this](const auto& event) { keyboard(event); });
    m_wayland.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
      if (surface == m_surface.wlSurface() && !entered && !m_dropdown.isSelectDropdownOpen()) {
        m_dispatcher.cancelPointerCapture();
      }
    });
    if (!m_surface.initialize(
            nullptr,
            {.width = 760,
             .height = 540,
             .minWidth = 520,
             .minHeight = 420,
             .title = i18n::tr("settings.welcome.title"),
             .appId = kWelcomeAppId}
        )) {
      return false;
    }
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_textInput);
    return true;
  }

  void WelcomeWindow::present(const std::string& token) { m_wayland.activateSurface(m_surface.wlSurface(), token); }

  void WelcomeWindow::keyboard(const KeyboardEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_dialogs.isOpen()) {
      if (!e.pressed || !m_dialogs.keyPressed(e)) {
        m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
      }
      return;
    }
    if (e.pressed && !e.modifiers && KeySymbol::isEscape(e.sym)) {
      if (m_step == Step::Welcome) {
        m_surface.close();
      } else {
        go(static_cast<Step>(static_cast<int>(m_step) - 1));
      }
      return;
    }
    if (e.pressed && KeySymbol::isTab(e.sym)) {
      m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab);
      return;
    }
    if (e.pressed && !e.modifiers && KeySymbol::isEnter(e.sym) && !m_dispatcher.focusedArea()) {
      advance();
      return;
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
  }

  void WelcomeWindow::prepare(bool layout) {
    if (!m_surface.width() || !m_surface.height() || !m_render.makeCurrent(m_surface.renderTarget())) {
      return;
    }
    auto& renderer = m_surface.renderTarget().renderer();
    const auto w = static_cast<float>(m_surface.width());
    const auto h = static_cast<float>(m_surface.height());
    if (m_dirty || !m_root || w != m_root->width() || h != m_root->height()) {
      auto focus = m_dispatcher.captureTabFocus();
      m_dialogs.detach();
      m_dropdown.closeSelectDropdown();
      m_dispatcher.setSceneRoot(nullptr);
      m_surface.setSceneRoot(nullptr);
      m_root = box(ColorRole::SurfaceContainerLow, w, h);
      m_root->setAnimationManager(&m_animations);
      m_root->setPopupContext(&m_dropdown);
      m_dropdown.setParent(
          m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
      );
      m_dirty = false;
      build(renderer, w, h);
      m_surface.setSceneRoot(m_root.get());
      m_dispatcher.setSceneRoot(m_root.get());
      m_root->layout(renderer);
      if (!m_transition) {
        m_dispatcher.restoreTabFocus(std::move(focus));
      }
      m_transition = false;
    } else if (layout || m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    m_close->setVisible(!m_surface.serverDecorated());
    m_dialogs.sync(*m_root, renderer);
    if (m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    m_dialogs.focusSearch();
    m_dispatcher.syncPointerHover();
  }

  void WelcomeWindow::rebuild() {
    m_dirty = true;
    m_surface.requestLayout();
  }
  void WelcomeWindow::go(Step step) {
    m_error.clear();
    m_step = step;
    m_transition = true;
    rebuild();
  }

  void WelcomeWindow::load() {
    m_ready = m_desktop.load(m_model).has_value() && m_umbriel.load(m_model).has_value();
    if (!m_ready) {
      m_error = i18n::tr("settings.welcome.unavailable");
      return;
    }
    m_error.clear();
    applyWindowStyle(m_model, m_render, Effect::Theme | Effect::Font);
    i18n::Service::instance().setLanguage(selected(m_model, "shell.lang"));
    scanWallpapers();
    m_initialMode = selected(m_model, "theme.mode");
    m_theme(m_initialMode == "Light", m_desktop.palette());
  }

  void WelcomeWindow::advance() {
    if (!m_ready) {
      load();
      rebuild();
      return;
    }
    if (m_step == Step::Finish) {
      finish(false);
      return;
    }
    go(static_cast<Step>(static_cast<int>(m_step) + 1));
  }

  void WelcomeWindow::problem(std::string_view key) {
    m_error = i18n::tr(key);
    rebuild();
  }

  void WelcomeWindow::finish(bool skip) {
    namespace ipc = desktop::ipc;
    const auto deadline = [] { return std::chrono::steady_clock::now() + std::chrono::seconds(2); };
    if (!skip) {
      if (m_model.state.pending(Storage::Compositor) && !m_umbriel.save(m_model)) {
        return problem("settings.welcome.keyboard-error");
      }
      if (m_model.state.pending(Storage::Desktop) && !m_desktop.save(m_model)) {
        return problem("settings.welcome.save-error");
      }
      if (!m_wallpaper.empty()) {
        const std::array<std::string_view, 1> args{m_wallpaper};
        if (!ipc::command(ipc::socketPath(), ipc::cmd::wallpaperSet, args, {}, deadline())) {
          return problem("settings.welcome.image-error");
        }
        m_wallpaper.clear();
      }
    }
    // A manually opened setup can be running against a Desktop that never
    // scheduled a welcome window. In that case there is nothing to dismiss.
    if (m_ready || m_desktop.writable()) {
      const auto reply = ipc::command(ipc::socketPath(), ipc::cmd::dismissWelcome, {}, {}, deadline());
      if (!reply && !reply.error().starts_with("unknown command: ")) {
        return problem("settings.welcome.dismiss-error");
      }
    }
    m_surface.close();
  }
} // namespace pollen
