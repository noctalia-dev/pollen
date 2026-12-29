#include "app/browser_window.h"

#include "app/file_chooser_session.h"
#include "app/page/browser_page.h"
#include "app/pointer_dispatch.h"
#include "app/startup_trace.h"
#include "app/tab_commands.h"
#include "app/window_resize_border.h"
#include "app/workspace_command.h"
#include "app/workspace_layout.h"
#include "config/settings.h"
#include "core/input/key_symbols.h"
#include "core/ui_phase.h"
#include "render/animation/animation_manager.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "ui/browser/file_tooltip.h"
#include "ui/builders.h"
#include "ui/controls/tooltip_presenter.h"
#include "ui/palette.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <array>
#include <linux/input-event-codes.h>
#include <stdexcept>

namespace {
  constexpr std::array<luciole::KeybindCommand, 9> kSelectTabCommands{
      luciole::KeybindCommand::SelectTab1, luciole::KeybindCommand::SelectTab2, luciole::KeybindCommand::SelectTab3,
      luciole::KeybindCommand::SelectTab4, luciole::KeybindCommand::SelectTab5, luciole::KeybindCommand::SelectTab6,
      luciole::KeybindCommand::SelectTab7, luciole::KeybindCommand::SelectTab8, luciole::KeybindCommand::SelectTab9,
  };

  void applyWindowControls(ToplevelSurface& surface, const luciole::BrowserSettings& settings) {
    surface.setWindowControlsEnabled(settings.showWindowControls);
    surface.setPreferCSD(!settings.useSSD);
  }

  struct WorkspaceKey {
    luciole::KeybindCommand key;
    WorkspaceCommand command;
  };
  // When two commands share a key, the later one wins.
  constexpr std::array kWorkspaceKeys{
      WorkspaceKey{luciole::KeybindCommand::ClosePane, WorkspaceCommand::ClosePane},
      WorkspaceKey{luciole::KeybindCommand::NewTab, WorkspaceCommand::NewTab},
      WorkspaceKey{luciole::KeybindCommand::ReopenTab, WorkspaceCommand::Reopen},
      WorkspaceKey{luciole::KeybindCommand::CloseTab, WorkspaceCommand::Close},
      WorkspaceKey{luciole::KeybindCommand::NewWindow, WorkspaceCommand::NewWindow},
      WorkspaceKey{luciole::KeybindCommand::SplitView, WorkspaceCommand::Split},
      WorkspaceKey{luciole::KeybindCommand::SwitchArea, WorkspaceCommand::SwitchArea},
      WorkspaceKey{luciole::KeybindCommand::DuplicateTab, WorkspaceCommand::Duplicate},
  };
} // namespace

BrowserWindow::BrowserWindow(
    luciole::WindowId id, WaylandConnection& connection, RenderContext& renderer, AnimationManager& animations,
    TextInputService& input, BrowserWindowHost& host, TabCommands& commands, luciole::TabWorkspace& model,
    const luciole::BrowserSettings& settings, std::unique_ptr<FileChooserSession> chooser
)
    : m_id(id), m_connection(connection), m_renderer(renderer), m_animations(animations), m_input(input), m_host(host),
      m_commands(commands), m_model(model), m_settings(settings), m_surface(connection),
      m_tabs(host, commands, model, settings, id, m_surface, m_dispatcher), m_dividers(host, model, id, m_surface),
      m_chooser(std::move(chooser)) {
  if (m_chooser) {
    m_surface.setParent(m_chooser->request().parentWindow, m_chooser->request().modal);
    m_tabs.hideTabs();
  }
  m_surface.setRenderContext(&m_renderer);
  m_surface.setAnimationManager(&m_animations);
  m_surface.setPrepareFrameCallback([this](bool, bool layout) { prepare(layout); });
  m_surface.setUpdateCallback([] {});
  m_surface.setFrameCallbacks(
      [] { luciole::startupRendered(); },
      [this] {
        luciole::startupFrameDone();
        if (!m_pendingActivationToken.empty()) {
          m_connection.extension<luciole::DesktopIntegration>().activate(
              std::exchange(m_pendingActivationToken, {}), m_surface.wlSurface()
          );
        }
        m_host.windowPresented();
      }
  );
  m_surface.setConfigureCallback([this](std::uint32_t, std::uint32_t) {
    dismissTooltip();
    m_dividers.cancelPreview();
    m_host.windowConfigured(m_surface);
    syncVisibility();
    m_surface.requestLayout();
  });
  m_surface.setOutputChangedCallback([this](wl_output* output) {
    m_visibleOnOutput = output != nullptr;
    syncVisibility();
  });
  m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) {
    // The resize border shows its cursor over whatever control lies under it.
    m_connection.extension<luciole::DesktopIntegration>().setCursorShape(
        serial, windowResizeCursor(m_resizeEdges, shape)
    );
  });
  m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) { inputFocusChanged(focused); });
  m_dispatcher.setHoverChangeCallback([this](InputArea*, InputArea*) {
    for (auto tab : m_mounted) {
      m_host.page(tab).syncSearchOrder();
    }
  });
  const bool choosing = m_chooser != nullptr;
  applyWindowControls(m_surface, m_settings);
  if (!m_surface.initialize(
          nullptr,
          {.width = choosing ? 900U : 1080U,
           .height = choosing ? 600U : 720U,
           .minWidth = 620,
           .minHeight = 400,
           .title = choosing ? m_chooser->windowTitle() : "Luciole",
           .appId = choosing ? "dev.noctalia.luciole-chooser" : "dev.noctalia.luciole"}
      )) {
    throw std::runtime_error("Cannot initialize a Luciole window.");
  }
  m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_input);
}

BrowserWindow::~BrowserWindow() = default;

BrowserPage* BrowserWindow::activePage() const {
  const auto window = m_model.windows().find(m_id);
  return window != m_model.windows().end() && window->second.active ? &m_host.page(window->second.active) : nullptr;
}

bool BrowserWindow::shows(luciole::TabId page) const { return std::ranges::contains(m_mounted, page); }

void BrowserWindow::attachChooser(BrowserPage& page) {
  m_pendingFooter = m_chooser->attach(page, m_surface, m_dispatcher, [this] { m_surface.close(); });
  m_pendingFooter->setParticipatesInLayout(false);
  m_pendingFooter->setZIndex(40);
  m_chooserFooter = m_pendingFooter.get();
}

void BrowserWindow::settingsChanged() {
  applyWindowControls(m_surface, m_settings);
  // Strip tooltips embed shortcut labels; rebuild them.
  m_tabs.refresh();
  m_surface.requestLayout();
}

void BrowserWindow::syncTitle() {
  if (m_chooser || m_closed || !m_surface.isRunning() || !m_model.windows().contains(m_id)) {
    return;
  }
  std::string title = "Luciole";
  if (m_settings.showFolderInTitle) {
    // The tab label of the active pane, so the strip and the title never disagree.
    const auto* page = activePage();
    if (page && page->location()) {
      title = StringUtils::windowTitleSingleLine(page->title() + " - Luciole");
    }
  }
  if (title != m_title) {
    m_title = std::move(title);
    m_surface.setTitle(m_title);
  }
}

void BrowserWindow::dismissTooltip() {
  if (m_tooltip) {
    m_tooltip->dismiss();
  }
}

void BrowserWindow::setClosed() {
  m_closed = true;
  dismissTooltip();
  // A chooser closed without an answer cancels its request.
  if (m_chooser) {
    m_chooser->windowClosed();
  }
}

void BrowserWindow::releasePages() {
  releaseChrome();
  for (auto tab : m_mounted) {
    m_host.page(tab).hide();
    m_host.page(tab).unmount();
  }
  m_mounted.clear();
}

void BrowserWindow::releasePage(luciole::TabId page) {
  if (m_chromeOwner == page) {
    releaseChrome();
  }
  m_host.page(page).hide();
  m_host.page(page).unmount();
  std::erase(m_mounted, page);
}

void BrowserWindow::destroyScene() {
  releaseChrome();
  for (auto tab : m_mounted) {
    m_host.page(tab).unmount();
  }
  m_mounted.clear();
  m_surface.setSceneRoot(nullptr);
  m_root.reset();
}

void BrowserWindow::focusChanged(bool entered) {
  auto* page = activePage();
  if (page) {
    page->windowFocusChanged(entered);
  }
  if (!entered) {
    dismissTooltip();
    m_surface.requestUpdate();
  } else if (!page || !page->popup()) {
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_input);
  }
}

void BrowserWindow::keyboard(const KeyboardEvent& event) {
  if (m_closed) {
    return;
  }
  const auto record = m_model.windows().find(m_id);
  if (record == m_model.windows().end() || !record->second.active) {
    return;
  }
  auto& page = m_host.page(record->second.active);
  if (page.popup()) {
    page.keyboard(event);
    return;
  }
  if (event.pressed && !event.preedit) {
    const auto matches = [&event](luciole::KeybindCommand command) {
      return luciole::keybindMatches(command, event.sym, event.modifiers);
    };
    if (!m_chooser && matches(luciole::KeybindCommand::CloseWindow)) {
      m_surface.close();
      return;
    }
    std::optional<WorkspaceCommand> command;
    for (const auto& entry : kWorkspaceKeys) {
      if (matches(entry.key)) {
        command = entry.command;
      }
    }
    if (command) {
      m_commands.defer(m_id, record->second.active, *command);
      return;
    }
    if (!page.overlay() && page.sidebarKey(event)) {
      return;
    }
    if (tabKey(event, record->second.activePane())) {
      return;
    }
    if (!page.overlay()
        && KeySymbol::isTab(event.sym)
        && (event.modifiers == 0 || event.modifiers == KeyMod::Shift)
        && page.completeLocationOnTab(event.modifiers)) {
      return;
    }
    const bool focusPrevious = matches(luciole::KeybindCommand::FocusPrevious);
    if (!page.overlay() && (focusPrevious || matches(luciole::KeybindCommand::FocusNext))) {
      if (page.inlineRenameTab(focusPrevious)) {
        return;
      }
      (void)m_dispatcher.cycleTabFocus(focusPrevious);
      m_surface.requestRedraw();
      return;
    }
    if (matches(luciole::KeybindCommand::Cancel) && (m_tabs.cancelGesture() || m_dividers.cancel())) {
      return;
    }
  }
  page.keyboard(event);
}

bool BrowserWindow::tabKey(const KeyboardEvent& event, const luciole::TabPane& pane) {
  const auto& tabs = pane.tabs;
  const bool previous = luciole::keybindMatches(luciole::KeybindCommand::PreviousTab, event.sym, event.modifiers);
  if (previous || luciole::keybindMatches(luciole::KeybindCommand::NextTab, event.sym, event.modifiers)) {
    if (!tabs.empty()) {
      const auto found = std::ranges::find(tabs, pane.selected);
      const auto index = found == tabs.end() ? std::size_t{0} : static_cast<std::size_t>(found - tabs.begin());
      m_host.selectTab(m_id, tabs[(index + (previous ? tabs.size() - 1 : 1)) % tabs.size()]);
    }
    return true;
  }
  for (std::size_t index = 0; index < kSelectTabCommands.size(); ++index) {
    if (!luciole::keybindMatches(kSelectTabCommands[index], event.sym, event.modifiers)) {
      continue;
    }
    // The last command selects the last tab, whatever its number.
    const auto tab = index + 1 == kSelectTabCommands.size() ? tabs.size() - 1 : index;
    if (!tabs.empty() && tab < tabs.size()) {
      m_host.selectTab(m_id, tabs[tab]);
    }
    return true;
  }
  return false;
}

void BrowserWindow::pointer(const PointerEvent& event) {
  if (m_tooltip) {
    if (!event.touch && (event.type == PointerEvent::Type::Enter || event.type == PointerEvent::Type::Motion)) {
      m_tooltip->resume();
      m_surface.requestUpdateOnly();
    } else {
      m_tooltip->dismiss();
      m_surface.requestUpdate();
    }
  }
  const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
  m_pointerX = x;
  m_pointerY = y;
  m_tabs.setPointer(x, y);
  m_resizeEdges = XDG_TOPLEVEL_RESIZE_EDGE_NONE;
  if (event.type == PointerEvent::Type::Leave) {
    m_tabs.cancelHoverScroll();
  }
  const auto found = m_model.windows().find(m_id);
  if (found == m_model.windows().end() || !found->second.active) {
    return;
  }
  const auto& window = found->second;
  auto& active = m_host.page(window.active);
  // A button held on the tab strip stays with the strip.
  if (m_dispatcher.pointerCaptured() && !m_pointerPage) {
    dispatchPointerEvent(m_dispatcher, event);
    return;
  }
  if (auto* page = m_host.popupOn(m_surface)) {
    m_tabs.cancelHoverScroll();
    page->pointer(event);
    return;
  }
  for (auto tab : m_mounted) {
    if (m_host.page(tab).dragging()) {
      m_tabs.cancelHoverScroll();
      m_host.page(tab).pointer(event);
      return;
    }
  }
  // A button held in a page stays with that page, wherever the pointer moves.
  if (m_dispatcher.pointerCaptured() && shows(m_pointerPage)) {
    m_tabs.cancelHoverScroll();
    m_host.page(m_pointerPage).pointer(event);
    return;
  }
  if (resizeBorderPointer(event, active)) {
    m_tabs.cancelHoverScroll();
    return;
  }
  // The active toolbar's suggestions can cover the other pane or the split divider.
  if (active.sidebarOverlays(x, y) || active.locationSuggestionsContain(x, y)) {
    m_tabs.cancelHoverScroll();
    m_pointerPage = window.active;
    active.pointer(event);
    return;
  }
  if (m_dividers.dragging()) {
    m_tabs.cancelHoverScroll();
    m_dividers.drag(event, active);
    return;
  }
  if (m_tabs.gesturePointer(event)) {
    return;
  }
  const bool pressed = event.type == PointerEvent::Type::Button && event.pressed;
  if (event.type == PointerEvent::Type::Button) {
    // Wayland uses evdev codes, not GTK/X11's numbered mouse buttons.
    const bool back = event.button == BTN_SIDE || event.button == BTN_BACK;
    const bool forward = event.button == BTN_EXTRA || event.button == BTN_FORWARD;
    if (back || forward) {
      if (pressed && !m_tabs.tabPressed()) {
        active.commitInlineRename();
        navigateHistory(back, x, y);
      }
      return;
    }
  }
  if (m_tabs.contains(x, y)) {
    m_pointerPage = 0;
    m_tabs.pointer(event, x, y);
    if (pressed) {
      active.commitInlineRename();
    }
    return;
  }
  m_tabs.cancelHoverScroll();
  if (m_dividers.press(event, active)) {
    return;
  }
  // Ordinary presses focus the pane first. Middle-click folder opening chooses tab activation separately.
  if (!active.overlay() && pressed && event.button != BTN_MIDDLE) {
    if (const auto tab = pageAt(x, y, window.active); tab != window.active) {
      m_model.focus(m_id, tab);
      m_surface.requestLayout();
      prepare();
    }
  }
  // Pane content goes to the page under the pointer; the chrome around the panes belongs to the active page.
  const auto currentActive = m_model.windows().at(m_id).active;
  const auto target = pageAt(x, y, currentActive);
  if (pressed && target != currentActive) {
    m_host.page(currentActive).commitInlineRename();
  }
  m_pointerPage = target;
  m_host.page(target).pointer(event);
}

void BrowserWindow::navigateHistory(bool back, float x, float y) {
  const auto active = m_model.windows().at(m_id).active;
  const auto target = pageAt(x, y, active);
  auto& page = m_host.page(target);
  if (page.overlay()) {
    page.overlayNavigate(back);
    return;
  }
  if (target != active) {
    m_model.focus(m_id, target);
    m_surface.requestLayout();
    prepare();
  }
  const auto action = back ? luciole::BrowserAction::Back : luciole::BrowserAction::Forward;
  PageContext& actions = page;
  if (actions.actionState(action, actions.actionRequest(false)).enabled) {
    actions.dispatchAction(action);
  }
}

bool BrowserWindow::resizeBorderPointer(const PointerEvent& event, BrowserPage& active) {
  // A press held on the tab strip, a tab, the pane divider or the preview's edge keeps the pointer until released.
  const bool held = m_tabs.gestureActive() || m_dividers.dragging();
  if (event.type == PointerEvent::Type::Leave
      || held
      || m_surface.serverDecorated()
      || m_surface.maximized()
      || m_surface.fullscreen()) {
    return false;
  }
  m_resizeEdges = windowResizeEdges(
      static_cast<float>(event.sx), static_cast<float>(event.sy), static_cast<float>(m_surface.width()),
      static_cast<float>(m_surface.height())
  );
  if (m_resizeEdges == XDG_TOPLEVEL_RESIZE_EDGE_NONE
      || event.type != PointerEvent::Type::Button
      || !event.pressed
      || event.button != BTN_LEFT) {
    return false;
  }
  active.commitInlineRename();
  m_surface.beginResize(event.serial, m_resizeEdges);
  return true;
}

luciole::TabId BrowserWindow::pageAt(float x, float y, luciole::TabId fallback) const {
  for (auto tab : m_mounted) {
    if (m_host.page(tab).contains(x, y)) {
      return tab;
    }
  }
  return fallback;
}

luciole::FileDropTarget BrowserWindow::externalDrop(float x, float y, const std::vector<luciole::Bookmark>* pins) {
  if (m_chooser) {
    return {};
  }
  dismissTooltip();
  const auto window = m_model.windows().find(m_id);
  if (window == m_model.windows().end() || !window->second.active) {
    return {};
  }
  auto& active = m_host.page(window->second.active);
  if (active.sidebarOverlays(x, y)) {
    return active.externalDrop(x, y, pins);
  }
  if (const auto tab = m_tabs.destination(x, y)) {
    return active.externalDestination(tab->first, tab->second);
  }
  return m_host.page(pageAt(x, y, window->second.active)).externalDrop(x, y, pins);
}

std::optional<std::pair<luciole::Location, LayoutRect>>
BrowserWindow::foreignDrop(luciole::TabId source, float x, float y) const {
  if (const auto* active = activePage(); active && active->sidebarOverlays(x, y)) {
    return std::nullopt;
  }
  if (auto tab = m_tabs.destination(x, y, source)) {
    return tab;
  }
  for (auto other : m_mounted) {
    if (other != source) {
      if (auto target = m_host.page(other).foreignTarget(x, y)) {
        return target;
      }
    }
  }
  return std::nullopt;
}

void BrowserWindow::inputFocusChanged(InputArea* focused) {
  for (auto tab : m_mounted) {
    m_host.page(tab).focusChanged(focused);
  }
  const auto found = m_model.windows().find(m_id);
  if (m_closed || focused == nullptr || found == m_model.windows().end()) {
    return;
  }
  // Keyboard focus decides the active pane: a press or Tab into the other pane activates it on the next frame,
  // which keeps the focus it just received.
  for (auto tab : m_mounted) {
    if (tab != found->second.active && m_host.page(tab).owns(focused)) {
      m_model.focus(m_id, tab);
      m_surface.requestLayout();
      return;
    }
  }
}

bool BrowserWindow::pageDragging() const {
  return std::ranges::any_of(m_mounted, [this](auto tab) { return m_host.page(tab).dragging(); });
}

void BrowserWindow::syncTooltip() {
  if (!m_tooltip) {
    return;
  }
  if (m_dividers.dragging()
      || m_tabs.tabPressed()
      || m_dispatcher.pointerCaptured()
      || m_host.popupOn(m_surface)
      || pageDragging()) {
    m_tooltip->dismiss();
    return;
  }
  std::optional<luciole::FileTooltipTarget> file;
  for (auto tab : m_mounted) {
    file = m_host.page(tab).fileTooltipAt(m_pointerX, m_pointerY);
    if (file) {
      break;
    }
  }
  m_tooltip->sync(
      m_surface.renderTarget().renderer(), *m_root, m_pointerX, m_pointerY,
      {static_cast<float>(m_surface.width()), static_cast<float>(m_surface.height())}, std::move(file)
  );
}

void BrowserWindow::syncVisibility() {
  const bool visible = !m_closed && m_surface.isRunning() && !m_surface.suspended() && m_visibleOnOutput;
  for (auto tab : m_mounted) {
    m_host.page(tab).windowVisibilityChanged(visible);
  }
  const auto window = m_model.windows().find(m_id);
  if (window != m_model.windows().end() && window->second.active && !shows(window->second.active)) {
    m_host.page(window->second.active).windowVisibilityChanged(visible);
  }
}

void BrowserWindow::prepare(bool layoutNeeded) {
  if (m_closed
      || !m_surface.isRunning()
      || !m_model.windows().contains(m_id)
      || !m_renderer.makeCurrent(m_surface.renderTarget())) {
    return;
  }
  UiPhaseScope phase(UiPhase::Layout);
  // Pointer motion and tooltip timers only resync the tooltip; hover changes that affect layout request it themselves.
  if (!layoutNeeded && m_root) {
    syncTooltip();
    return;
  }
  const auto window = m_model.windows().at(m_id);
  if (!window.active) {
    return;
  }
  if (!m_root) {
    buildScene();
  }
  if (m_backgroundOpacity != m_settings.backgroundOpacity) {
    m_backgroundOpacity = m_settings.backgroundOpacity;
    m_background->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow, static_cast<float>(m_backgroundOpacity)));
  }
  if (m_pendingFooter) {
    m_root->addChild(std::move(m_pendingFooter));
  }
  auto& active = m_host.page(window.active);
  active.ensureScene();
  if (m_chromeOwner != window.active) {
    takeChrome(window.active);
  }
  m_tabs.rebuild(window, active.overlay(), !m_pointerPage);
  syncTitle();
  const auto tab = m_model.visible(window);
  m_tabs.setSplit(tab.secondary != 0);
  mount(active.overlay() ? std::vector{window.active} : tab.pages(), window.active);
  syncVisibility();
  layout(window, tab, active);
}

void BrowserWindow::buildScene() {
  m_root = ui::column({.out = &m_background, .align = FlexAlign::Stretch});
  m_root->setAnimationManager(&m_animations);
  m_surface.setSceneRoot(m_root.get());
  m_dispatcher.setSceneRoot(m_root.get());
  auto tooltip = std::make_unique<TooltipPresenter>([this] { m_surface.requestUpdateOnly(); });
  m_tooltip = tooltip.get();
  m_root->addChild(std::move(tooltip));
  m_dividers.build(*m_root);
  m_tabs.build(*m_root);
  auto bar = ui::box({.out = &m_activePaneBar, .fill = colorSpecFromRole(ColorRole::Primary), .visible = false});
  bar->setParticipatesInLayout(false);
  bar->setRadius(1.0F);
  bar->setZIndex(40);
  m_root->addChild(std::move(bar));
  auto backdrop = ui::box({.out = &m_dialogBackdrop, .fill = colorSpecFromRole(ColorRole::Scrim), .visible = false});
  backdrop->setParticipatesInLayout(false);
  backdrop->setHitTestVisible(false);
  backdrop->setOpacity(0.5F);
  backdrop->setZIndex(100);
  m_root->addChild(std::move(backdrop));
}

void BrowserWindow::takeChrome(luciole::TabId page) {
  auto& active = m_host.page(page);
  auto* previous = m_chromeOwner ? &m_host.page(m_chromeOwner) : nullptr;
  releaseChrome();
  if (previous) {
    active.reusePlacesFrom(*previous);
  }
  auto toolbar = active.takeToolbar();
  m_toolbar = toolbar.get();
  toolbar->setParticipatesInLayout(false);
  toolbar->setVisible(true);
  toolbar->setZIndex(40);
  m_root->addChild(std::move(toolbar));
  active.takeSidebar(*m_root);
  active.sidebar()->setParticipatesInLayout(false);
  active.sidebar()->setZIndex(30);
  m_chromeOwner = page;
}

void BrowserWindow::releaseChrome() {
  if (!m_chromeOwner) {
    return;
  }
  auto& page = m_host.page(m_chromeOwner);
  page.deactivate();
  if (m_toolbar && m_toolbar->parent()) {
    page.returnToolbar(m_toolbar->parent()->removeChild(m_toolbar));
  }
  m_toolbar = nullptr;
  page.returnSidebar();
  m_chromeOwner = 0;
}

void BrowserWindow::mount(const std::vector<luciole::TabId>& pages, luciole::TabId active) {
  for (auto tab : m_mounted) {
    if (!std::ranges::contains(pages, tab)) {
      auto& page = m_host.page(tab);
      page.hide();
      page.unmount();
    }
  }
  m_mounted = pages;
  for (auto tab : pages) {
    auto& page = m_host.page(tab);
    page.ensureScene();
    page.mount(*m_root);
    page.root()->setParticipatesInLayout(false);
    page.root()->setZIndex(tab == active ? 10 : 0);
  }
}

void BrowserWindow::layout(const luciole::TabWindow& window, const luciole::TabLayout& tab, BrowserPage& active) {
  auto& renderer = m_surface.renderTarget().renderer();
  const auto width = static_cast<float>(m_surface.width()), height = static_cast<float>(m_surface.height());
  const float stripHeight = m_tabs.visible() ? kTabStripHeight : 0.0F;
  m_root->arrange(renderer, {0, 0, width, height});
  const float footer = m_chooser ? kChooserFooterHeight : 0.0F;
  if (m_chooserFooter) {
    m_chooser->sync();
    m_chooserFooter->arrange(renderer, {0, height - footer, width, footer});
  }
  m_toolbar->setVisible(!active.overlay());
  active.sidebar()->setVisible(!active.overlay());
  if (active.overlay()) {
    m_dividers.hide();
    m_activePaneBar->setVisible(false);
    active.setPreviewBounds(std::nullopt);
    active.prepare({0, stripHeight, width, height - stripHeight - footer}, true, false);
    m_tabs.layout(renderer, window, pageDragging());
    syncTooltip();
    return;
  }
  m_toolbar->arrange(renderer, {0, stripHeight, width, kNavigationToolbarHeight});
  // Chrome (tabs, toolbar, sidebar) wraps one flush content plane: panes and the docked preview touch, separated
  // only by 1px lines; the plane's top-left corner is rounded where it meets the sidebar.
  const float top = stripHeight + kNavigationToolbarHeight;
  const float bodyHeight = std::max(1.0F, height - top - footer);
  active.prepareSidebar(width);
  const float left = active.sidebarWidth();
  active.arrangeSidebar(renderer, top, bodyHeight);
  const auto areas = m_dividers.layout(renderer, active, tab, {left, top, width - left, bodyHeight});
  for (auto page : m_mounted) {
    m_host.page(page).setPreviewBounds(page == window.active ? areas.preview : std::nullopt);
  }
  // The active pane of a split view carries a Primary bar along its top edge.
  const bool split = tab.secondary != 0;
  m_activePaneBar->setVisible(split);
  for (std::size_t index = 0; index < m_mounted.size(); ++index) {
    const auto page = m_mounted[index];
    const auto& bounds = areas.panes[index];
    if (split && page == window.active) {
      // Inset by the corner radius on both ends so it reads as an indicator, not a clipped border.
      const float radius = workspaceRadius();
      m_activePaneBar->arrange(renderer, {bounds.x + radius, top, std::max(0.0F, bounds.width - radius * 2), 2});
    }
    m_host.page(page).prepare(bounds, page == window.active, index == 0 && left > 0, m_tabs.paneBar(index));
  }
  m_tabs.layout(renderer, window, pageDragging());
  active.layoutNavigation(renderer);
  syncTooltip();
  m_dialogBackdrop->setVisible(std::ranges::any_of(m_mounted, [this](auto page) {
    return m_host.page(page).dimsWindow();
  }));
  m_dialogBackdrop->arrange(renderer, {0, 0, width, height});
}
