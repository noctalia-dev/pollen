#include "app/settings_window.h"

#include "app/problem_panel.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/log.h"
#include "features/apps/app_icon.h"
#include "features/displays/monitors.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/fonts.h"
#include "render/animation/motion_service.h"
#include "render/core/async_texture_cache.h"
#include "render/render_context.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  namespace {
    using namespace parts;
    constexpr float kBodyPad = Style::spaceLg;
    constexpr float kMaxContentWidth = 1040;

    void empty(Box& n) {
      while (n.children().size() > 1) {
        n.removeChild(n.children().back().get());
      }
    }
  } // namespace

  SettingsWindow::SettingsWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)),
        m_config({
            .model = m_model,
            .navigation = m_navigation,
            .canRefresh = [this] { return canRefreshConfig(); },
            .refreshReady = [this] { m_surface.requestUpdateOnly(); },
            .paletteChanged =
                [this] {
                  // Repaint without replacing focused controls or touching their pending edits.
                  m_theme(selected(m_model, "theme.mode") == "Light", m_config.desktop().palette());
                  m_header.invalidateLogo();
                  if (m_navigation.atCategory() && m_navigation.query().empty() && canRefreshConfig()) {
                    // Category banners bake the palette into a texture when the screen is built. During an edit they
                    // wait for the next rebuild, which would discard a drag or unsaved text.
                    requestBody(true);
                  } else {
                    m_surface.requestUpdateOnly();
                  }
                },
            .edited =
                [this] {
                  // Undoing an earlier reset would overwrite this edit.
                  if (m_toast.offersUndo()) {
                    clearFeedback();
                  }
                },
            .desktopSaved =
                [this] {
                  if (visibleExtra() == PageExtra::CalendarAccounts) {
                    m_calendar.refresh();
                  }
                  // The desktop may have dropped an override, leaving nothing to reset.
                  m_actionsDirty = true;
                  m_surface.requestLayout();
                },
            .failed = [this] { clearFeedback(); },
            .rebuild =
                [this] {
                  if (m_body) {
                    requestBody(true);
                  }
                },
            .applyEffects = [this](std::uint16_t effects) { applyEffects(effects); },
        }),
        m_decoration([this] {
          m_chromeDirty = true;
          m_surface.requestLayout();
        }),
        m_keybindCapture({
            .wayland = m_wayland,
            .surface = m_surface,
            .recordingChord = [this] { return recordingChord(); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
        }),
        m_surface(wayland), m_dropdown(wayland, render), m_toast([this] {
          m_actionsDirty = true;
          m_surface.requestLayout();
        }),
        m_tooltip([this] { m_surface.requestLayout(); }),
        m_dialogs({
            .dispatcher = m_dispatcher,
            .closeDropdown = [this] { m_dropdown.closeSelectDropdown(); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .draftClosed =
                [this] {
                  clearFeedback();
                  requestBody(true);
                },
        }),
        m_pickerDialog({
            .dispatcher = m_dispatcher,
            .closeDropdown = [this] { m_dropdown.closeSelectDropdown(); },
            .requestLayout = [this] { m_surface.requestLayout(); },
        }),
        m_rules({
            .model = m_model,
            .navigation = m_navigation,
            .dialogs = m_dialogs,
            .umbriel = m_config.umbriel(),
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .clearFeedback = [this] { clearFeedback(); },
            .requestBody = [this] { requestBody(true); },
            .saveUmbriel = [this] { return m_config.save(ConfigSync::Backend::Umbriel); },
            .closeListPicker = [this](std::string_view field) { m_controls.closeListPicker(field); },
            .addEntryActions = [this](
                                   Flex& line, Collection& collection, std::size_t index
                               ) { m_collections.addEntryActions(line, collection, index); },
            .makeControl = [this](const Setting& field) { return m_controls.control(field); },
            .addListEditor = [this](Flex& block, const Setting& field) { m_controls.addListEditor(block, field); },
        }),
        m_display({
            .model = m_model,
            .dialogs = m_dialogs,
            .umbriel = m_config.umbriel(),
            .canPreview = [this] { return !m_config.umbrielFailed() && !m_dialogs.isOpen(); },
            .invalidateRefresh = [this] { m_config.umbrielChanged(); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .rebuildBody = [this] { requestBody(true); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .shiftHeld = [this] { return (m_wayland.keyboardModifiers() & KeyMod::Shift) != 0; },
        }),
        m_keybinds({
            .model = m_model,
            .dialogs = m_dialogs,
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .clearFeedback = [this] { clearFeedback(); },
            .requestBody = [this] { requestBody(true); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .setFocus = [this](InputArea* area) { m_dispatcher.setFocus(area); },
            .saveUmbriel = [this] { return m_config.save(ConfigSync::Backend::Umbriel); },
        }),
        m_widgets({
            .model = m_model,
            .navigation = m_navigation,
            .config = m_config,
            .dialogs = m_dialogs,
            .picker = m_pickerDialog,
            .dragController = m_widgetDrag,
            .canEditDesktop = [this] { return m_config.canEditDesktop(); },
            .saveDesktop = [this] { return m_config.save(ConfigSync::Backend::Desktop); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .requestBody = [this] { requestBody(true); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .closeListPicker = [this] { m_controls.closeListPicker(); },
            .setHighlightNode = [this](Node* node) { m_layout.highlight = node; },
            .addSettingRows = [this](
                                  Flex& content, const std::vector<const Setting*>& fields
                              ) { m_controls.addSettingRows(content, fields); },
        }),
        m_calendar({
            .dialogs = m_dialogs,
            .pickerDialog = m_pickerDialog,
            .fileChooser = m_fileChooser,
            .canEditDesktop = [this] { return m_config.canEditDesktop(); },
            .activationToken = [this] { return m_wayland.requestActivationToken(m_surface.wlSurface()); },
            .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
            .requestBody = [this] { refreshBody(visibleExtra() == PageExtra::CalendarAccounts); },
            .refreshDesktop = [this] { m_config.desktopChanged(); },
            .enableSync =
                [this] {
                  const auto& field = setting("calendar.enabled");
                  if (m_model.set(field, true)) {
                    m_config.commit(field);
                  }
                },
        }),
        m_network({
            .dialogs = m_dialogs,
            .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
            .requestBody = [this] { refreshBody(connectionsVisible()); },
        }),
        m_time({
            .dialogs = m_dialogs,
            .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
            .requestBody = [this] { refreshBody(visibleExtra() == PageExtra::SystemClock); },
        }),
        m_users({
            .model = m_model,
            .dialogs = m_dialogs,
            .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
            .refresh =
                [this](bool identity) {
                  if (identity) {
                    m_chromeDirty = true;
                  }
                  if (identity
                      || (isProfilePage(m_navigation.location().page)
                          && m_navigation.query().empty()
                          && !m_dialogs.isOpen())) {
                    requestBody(true);
                  }
                },
            .choosePicture =
                [this](auto choose) { m_controls.openFilePicker(setting("shell.avatar_path"), std::move(choose)); },
            .setOverride =
                [this](const std::string& file) {
                  const auto& field = setting("shell.avatar_path");
                  if (!m_controls.controlEnabled(field)) {
                    return false;
                  }
                  m_controls.change(field, file);
                  return !m_config.desktopFailed() && selected(m_model, field.id) == file;
                },
            .invalidatePicture =
                [this](const std::string& file) {
                  if (auto* cache = m_render.asyncTextureCache(); cache && !file.empty()) {
                    cache->invalidatePath(file);
                  }
                },
        }),
        m_controls(
            pageHost(),
            {
                .pickerDialog = m_pickerDialog,
                .fileChooser = m_fileChooser,
                .releaseInput =
                    [this] {
                      m_dropdown.closeSelectDropdown();
                      m_dispatcher.setFocus(nullptr);
                    },
                .addBarSections = [this](Flex& content) { m_widgets.addWidgetSections(content, m_layout.width); },
                .addHomeLayout = [this](Flex& block, const Setting& field) { m_homeLayout.add(block, field); },
                .appIcon = [this](const auto& app, float size) { return appIcon(app, size); },
                .chooseApp = [this](
                                 std::string key, std::string title, Association target
                             ) { m_appPicker.open(std::move(key), std::move(title), std::move(target)); },
                .previewChanged = [this] { m_previewDirty = true; },
            }
        ),
        m_bluetooth(pageHost(), m_controls), m_sound(pageHost()),
        m_homeLayout(
            pageHost(),
            {
                .dragController = m_widgetDrag,
                .openPicker = [this](std::string column) { m_widgets.openPicker(std::move(column)); },
                .controlEnabled = [this](const Setting& field) { return m_controls.controlEnabled(field); },
            }
        ),
        m_collections(pageHost(), [this] { m_controls.closeListPicker(); }),
        m_appPicker(
            pageHost(), [this](const auto& app, float size) { return appIcon(app, size); },
            [this] {
              m_chromeDirty = true;
              requestBody();
            }
        ),
        m_pages(
            pageHost(),
            {
                .controls = m_controls,
                .collections = m_collections,
                .appPicker = m_appPicker,
                .display = m_display,
                .widgets = m_widgets,
                .rules = m_rules,
                .keybinds = m_keybinds,
                .calendar = m_calendar,
                .network = m_network,
                .bluetooth = m_bluetooth,
                .sound = m_sound,
                .time = m_time,
                .users = m_users,
            }
        ),
        m_header({
            .navigation = m_navigation,
            .surface = m_surface,
            .back = [this] { back(); },
            .forward = [this] { forward(); },
            .search = [this](const std::string& query) { changeQuery(query); },
            .submitSearch =
                [this](const std::string& query) {
                  const auto hits = search(query, m_model.keybinds.items(), m_config.umbriel().writable());
                  if (!hits.empty()) {
                    const auto& target = page(hits.front().pageId);
                    m_keybinds.setFilter(hits.front().keybindQuery, hits.front().settingId);
                    navigate({target.domain, target.id}, hits.front().settingId);
                  }
                },
            .canChooseTheme = [this] { return m_controls.controlEnabled(setting("theme.mode")); },
            .chooseTheme =
                [this](bool light) { m_controls.change(setting("theme.mode"), std::string(light ? "Light" : "Dark")); },
        }) {
    m_model.setMonitors(connectedMonitors(wayland.outputs()));
    m_config.start();
    m_refreshTimer.startRepeating(std::chrono::seconds(3), [this] {
      m_config.reconnect();
      refreshServices();
      m_config.refresh();
    });
    m_wayland.outputs().setChangeCallback([this] { m_config.refresh(); });
    // Match the compositor's negotiated decoration mode, not a guessed desktop
    // environment name. Umbriel only advertises the manager in prefer_no_csd mode.
    m_surface.setRoleLifecycleCallbacks(
        [this](xdg_toplevel* role) { m_decoration.attach(m_wayland.extension<DecorationManager>(), role); },
        [this] {
          m_keybindCapture.stop();
          m_decoration.detach();
        }
    );
    m_widgetDrag.setPreviewAbovePointer(true);
    m_widgetDrag.setDropCallback(
        [this](const std::string& callback, const std::string& payload, const std::string& target) {
          const auto move = reorderMove(callback, payload, target);
          if (!move || !m_config.canEditDesktop()) {
            return;
          }
          if (move->kind == ReorderKind::Home) {
            const auto& field = setting("control_center.home_left");
            if (m_controls.controlEnabled(field)
                && m_controls.controlEnabled(setting("control_center.home_right"))
                && m_model.moveHomeControl(move->source, move->from, move->destination, move->to)) {
              m_config.commit(field);
            }
          } else if (m_model.moveWidget(move->source, move->from, move->destination, move->to)) {
            m_config.save(ConfigSync::Backend::Desktop);
            requestBody(true);
          }
        }
    );
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setDebugName("pollen-settings");
    m_surface.setCloseRequestCallback([this] { return m_users.canClose(); });
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setScaleChangedCallback([this](auto) {
      m_header.invalidateLogo();
      m_surface.requestLayout();
    });
    m_surface.setPrepareFrameCallback([this](bool u, bool l) { prepare(u, l); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setHoverChangeCallback([this](InputArea*, InputArea* area) { m_tooltip.schedule(area); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) {
      if (InputDispatcher::keyboardModality()) {
        m_tooltip.schedule(focused);
      }
      if (m_keybindCapture.hasSession() && !recordingChord()) {
        m_keybindCapture.stop();
      }
      if (focused && InputDispatcher::keyboardModality()) {
        if (auto* scroll = findEnclosingScrollView(focused)) {
          scroll->requestScrollIntoView(focused);
          m_surface.requestLayout();
        }
      }
    });
    m_wayland.setPointerEventCallback([this](const auto& e) { pointer(e); });
    m_wayland.setKeyboardEventCallback([this](const auto& e) { keyboard(e); });
    m_wayland.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
      if (surface != m_surface.wlSurface()) {
        return;
      }
      if (entered) {
        m_config.refresh();
        m_keybindCapture.sync();
      } else {
        if (recordingChord()) {
          m_dispatcher.setFocus(nullptr);
        }
        m_keybindCapture.stop();
        if (!m_dropdown.isSelectDropdownOpen()) {
          m_dispatcher.cancelPointerCapture();
        }
      }
    });
    m_wayland.setKeyboardModifiersCallback([this](std::uint32_t) {
      if (m_keybindCapture.finishing()) {
        m_keybindCapture.finish();
      }
    });
  }

  SettingsWindow::~SettingsWindow() {
    if (m_dialogs.editsDraft()) {
      m_dialogs.close();
    }
    m_wayland.outputs().setChangeCallback({});
    m_keybindCapture.stop();
    m_wayland.setKeyboardModifiersCallback({});
    m_wayland.setKeyboardFocusCallback({});
    m_wayland.setKeyboardEventCallback({});
    m_wayland.setPointerEventCallback({});
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setHoverChangeCallback({});
    m_dispatcher.setFocusChangeCallback({});
    m_dispatcher.setSceneRoot(nullptr);
    m_dispatcher.setTextInputContext(nullptr, nullptr);
    m_surface.setSceneRoot(nullptr);
    m_root.reset();
  }

  bool SettingsWindow::open(std::uint32_t width, std::uint32_t height, Location initial) {
    m_navigation.start(std::move(initial));
    if (!m_surface.initialize(
            nullptr,
            {.width = width,
             .height = height,
             .minWidth = 800,
             .minHeight = 580,
             .title = i18n::tr("settings.window.title"),
             .appId = kSettingsAppId}
        )) {
      return false;
    }
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_textInput);
    return true;
  }

  void SettingsWindow::prepare(bool, bool needsLayout) {
    if (!m_surface.width() || !m_surface.height()) {
      return;
    }
    auto& renderer = m_surface.renderTarget().renderer();
    if (!m_render.makeCurrent(m_surface.renderTarget())) {
      return;
    }
    m_config.applyRefresh();
    const bool resized = m_width != m_surface.width() || m_height != m_surface.height();
    // An open dialog restores its own focus.
    m_restoreFocus = m_restoreFocus && !m_dialogs.isOpen();
    if (resized || m_chromeDirty || !m_root) {
      const bool keepFocus = m_restoreFocus || (resized && !m_dialogs.isOpen());
      auto focus = keepFocus ? m_dispatcher.captureTabFocus() : InputDispatcher::TabFocusSnapshot{};
      if (resized && m_scroll && !m_bodyDirty) {
        m_restoreScroll = m_scroll->scrollOffset();
      }
      m_width = m_surface.width();
      m_height = m_surface.height();
      rebuildChrome();
      rebuildBody();
      m_root->layout(renderer);
      if (keepFocus) {
        m_dispatcher.restoreTabFocus(std::move(focus));
      }
      m_restoreFocus = false;
    } else {
      if (m_bodyDirty) {
        auto focus = m_restoreFocus ? m_dispatcher.captureTabFocus() : InputDispatcher::TabFocusSnapshot{};
        rebuildBody();
        m_root->layout(renderer);
        if (m_restoreFocus) {
          m_dispatcher.restoreTabFocus(std::move(focus));
        }
        m_restoreFocus = false;
      }
      if (m_previewDirty) {
        m_pages.redrawPreviews();
        m_previewDirty = false;
      }
      if (needsLayout || m_root->layoutDirty()) {
        m_root->layout(renderer);
      }
    }
    m_header.syncLogo(renderer, m_surface.effectiveBufferScale());
    m_dialogs.sync(*m_root, renderer);
    m_pickerDialog.sync(*m_root, renderer);
    // A failed save can reopen an editor in this frame. Its body anchors the feedback above it.
    if (m_actionsDirty) {
      updateActions();
    }
    if (m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    m_dialogs.focusSearch();
    m_dispatcher.syncPointerHover();
    const bool blocked = m_dispatcher.pointerCaptured() || m_dropdown.isSelectDropdownOpen();
    const auto* hinted = InputDispatcher::keyboardModality() ? m_dispatcher.focusedArea() : m_dispatcher.hoveredArea();
    m_tooltip.sync(*m_root, renderer, blocked ? nullptr : hinted);
  }

  void SettingsWindow::requestBody(bool keepScroll) {
    if (m_widgets.editing()) {
      m_dialogs.rebuild();
    }
    m_restoreScroll = keepScroll && m_scroll ? m_scroll->scrollOffset() : 0;
    m_restoreFocus = keepScroll;
    m_bodyDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::refreshServices() {
    const auto extra = visibleExtra();
    const bool ready = canRefreshConfig();
    if (ready && extra == PageExtra::Sound) {
      m_sound.refresh();
    }
    const bool connections = ready && connectionsVisible();
    if (connections) {
      m_bluetooth.refresh();
    }
    if (m_calendar.pending() || extra == PageExtra::CalendarAccounts) {
      m_calendar.refresh();
    }
    if (ready && isProfilePage(m_navigation.location().page) && m_navigation.query().empty()) {
      m_users.refresh();
    }
    if (ready && extra == PageExtra::SystemClock) {
      m_time.refresh();
    }
    if (m_network.pending() || (connections && m_navigation.isExpanded(desktop::ipc::network::page))) {
      m_network.refresh();
    }
  }

  PageExtra SettingsWindow::visibleExtra() const {
    const auto* current = findPage(m_navigation.location().page);
    return current && m_navigation.query().empty() && !m_appPicker.isOpen() ? current->extra : PageExtra::None;
  }

  void SettingsWindow::refreshBody(bool visible) {
    if (visible && !m_bodyDirty && canRefreshConfig()) {
      requestBody(true);
    }
  }

  bool SettingsWindow::canRefreshConfig() const {
    const auto* focus = m_dispatcher.focusedArea();
    return !m_dialogs.isOpen()
        && !m_pickerDialog.isOpen()
        && !m_model.displayDirty()
        && !m_dispatcher.pointerCaptured()
        && !m_dropdown.isSelectDropdownOpen()
        && !(focus && focus->textInputClient());
  }

  void SettingsWindow::applyEffects(std::uint16_t effects) {
    MotionService::instance().setEnabled(enabled(m_model, "shell.animation.enabled"));
    if (effects & Effect::Theme) {
      Style::setCornerRadiusScale(static_cast<float>(std::get<int>(m_model.get("shell.corner_radius_scale"))) / 100.F);
      const auto flag = [this](const char* id) { return std::get<bool>(m_model.get(id)); };
      Style::setButtonBordersEnabled(flag("shell.button_borders"));
      Style::setInputBordersEnabled(flag("shell.input_borders"));
      Style::setPopupBordersEnabled(flag("shell.popup_borders"));
      Style::setCardBordersEnabled(flag("shell.card_borders"));
      Style::setPopupShadowsEnabled(flag("shell.popup_shadows"));
      m_theme(selected(m_model, "theme.mode") == "Light", m_config.desktop().palette());
    }
    if (effects & Effect::Font) {
      namespace fonts = desktop::ipc::fonts;
      m_render.setTextFontFamily(
          m_model.fontFamily(setting(fonts::id(fonts::family))),
          m_model.fontFamily(setting(fonts::id(fonts::monospace)))
      );
      m_render.setTextScale(
          static_cast<float>(std::get<int>(m_model.get(fonts::id(fonts::size)))) / Style::fontSizeBody
      );
    }
    if (effects & Effect::Language) {
      i18n::Service::instance().setLanguage(selected(m_model, "shell.lang"));
      m_surface.setTitle(i18n::tr("settings.window.title"));
    }
    if (effects & (Effect::Theme | Effect::Font | Effect::Language | Effect::Chrome)) {
      m_chromeDirty = true;
    }
    if (!m_bodyDirty && (m_chromeDirty || (effects & (Effect::Rebuild | Effect::KeybindModifier)))) {
      requestBody(true);
    }
  }

  void SettingsWindow::feedback(const std::string& message, Notice kind, std::function<void()> undo) {
    if (!message.empty()) {
      m_toast.show(message, kind, std::move(undo));
    }
    m_actionsDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::openWidget(desktop::ipc::WidgetLink link) {
    if (!m_config.desktopFailed()) {
      const auto lane = m_model.selectWidgetLayout(link.bar, link.widget, link.monitor);
      if (!lane.empty()) {
        m_navigation.setHighlight(std::string(lane));
        m_widgets.openEditor(std::move(link.widget));
      }
    }
  }

  void SettingsWindow::present(const std::string& page, const std::string& activationToken) {
    auto widget = desktop::ipc::WidgetLink::parse(page);
    if (widget && m_widgets.editing() && !m_pickerDialog.isOpen() && !m_dialogs.editsDraft()) {
      m_dialogs.close();
    }
    if (const auto* target = findPage(widget ? "bars" : std::string_view(page));
        target && !m_dialogs.isOpen() && !m_pickerDialog.isOpen()) {
      navigate({target->domain, target->id});
      if (widget) {
        openWidget(std::move(*widget));
      }
    }
    m_wayland.activateSurface(m_surface.wlSurface(), activationToken);
  }

  void SettingsWindow::navigate(Location location, std::string highlight) {
    m_appPicker.reset();
    m_widgets.resetSurfaceState();
    m_controls.closeListPicker();
    m_header.clearSearch();
    m_navigation.open(std::move(location), std::move(highlight));
    showLocation();
  }

  void SettingsWindow::showLocation() {
    clearFeedback();
    if (visibleExtra() == PageExtra::DisplayMap || m_navigation.location().page == "templates") {
      m_config.refresh();
    }
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::back() {
    if (m_appPicker.isOpen()) {
      m_appPicker.cancel();
      return;
    }
    if (m_widgets.editing()) {
      m_dialogs.close();
      return;
    }
    if (!m_navigation.query().empty()) {
      clearSearch();
      return;
    }
    if (m_navigation.canGoBack()) {
      m_navigation.back();
      showLocation();
    }
  }

  void SettingsWindow::forward() {
    if (m_navigation.canGoForward()) {
      m_appPicker.reset();
      m_navigation.forward();
      showLocation();
    }
  }

  void SettingsWindow::clearSearch() {
    m_header.clearSearch();
    m_navigation.clearSearch();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::changeQuery(std::string query) {
    m_navigation.search(std::move(query));
    m_appPicker.reset();
    clearFeedback();
    requestBody();
  }

  void SettingsWindow::rebuildChrome() {
    m_keybindCapture.stop();
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
    m_scroll = nullptr;
    m_toast.detach();
    m_tooltip.detach();
    m_header.detach();
    m_pages.forget();
    m_dialogs.detach();
    m_pickerDialog.detach();
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    const bool compact = w < 900;
    auto categories = categoryList(m_navigation, compact, [this](Location target) { navigate(std::move(target)); });

    // Fit translated labels while keeping most of a narrow window for the page.
    auto& renderer = m_surface.renderTarget().renderer();
    const float navWidth = categories->content()->measure(renderer, LayoutConstraints{}).width + 2 * Style::spaceMd;
    const float rail = std::min(w * .30F, std::max(compact ? 192.F : 228.F, navWidth));
    m_root = box(ColorRole::SurfaceContainerLow, w, h);
    m_widgetDrag.setOverlayRoot(m_root.get());
    m_root->setAnimationManager(&m_animations);
    m_root->setPopupContext(&m_dropdown);
    m_dropdown.setParent(
        m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
    );
    auto header = m_header.build(renderer, w, rail, m_decoration.active());
    place(*m_root, std::move(header), 0, 0);

    m_bodyWidth = w - rail;
    m_bodyHeight = h - Header::kHeight;
    auto sidebar = column(Style::spaceXs);
    sidebar->setSize(rail, m_bodyHeight);
    sidebar->setPadding(kBodyPad, Style::spaceMd, Style::spaceMd, Style::spaceMd);
    auto account = m_users.accountTile(renderer, isProfilePage(m_navigation.location().page), [this] {
      navigate({"system", "profile"});
    });
    LayoutConstraints constraints;
    constraints.setExactWidth(rail - 2 * Style::spaceMd);
    const float accountHeight = account->measure(renderer, constraints).height;
    categories->setSize(
        rail - 2 * Style::spaceMd, m_bodyHeight - kBodyPad - Style::spaceMd - Style::spaceXs - accountHeight
    );
    sidebar->addChild(std::move(categories));
    sidebar->addChild(std::move(account));
    place(*m_root, std::move(sidebar), 0, Header::kHeight);

    // Let the window clip the bottom and right strokes, leaving only the shared edge with the header and sidebar.
    constexpr float stroke = Style::borderWidth;
    m_body =
        place(*m_root, box(ColorRole::Surface, m_bodyWidth + stroke, m_bodyHeight + stroke), rail, Header::kHeight);
    m_body->setBorder(kSubtleOutline, stroke);
    m_body->setStyleRadii({2 * Style::radiusXl, 0, 0, 0});

    m_surface.setSceneRoot(m_root.get());
    m_dispatcher.setSceneRoot(m_root.get());
    m_chromeDirty = false;
    m_bodyDirty = true;
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildBody() {
    if (!m_keybindCapture.finishing()) {
      m_keybindCapture.stop();
    }
    m_widgetDrag.cancel();
    m_dropdown.closeSelectDropdown();
    m_layout.highlight = nullptr;
    m_pages.forget();
    m_scroll = nullptr;
    empty(*m_body);
    m_layout.width = std::min(m_bodyWidth - 2 * kBodyPad, kMaxContentWidth);
    const float left = (m_bodyWidth - m_layout.width) / 2;
    // The first card lines up with the navigation rail.
    float scrollTop = kBodyPad - Style::spaceXs;
    float contentTop = Style::spaceXs;
    const bool atCategory = m_navigation.atCategory();
    if (!m_navigation.query().empty() || !atCategory) {
      auto crumb = row(Style::spaceXs);
      crumb->setSize(m_layout.width, 0);
      if (!m_navigation.query().empty()) {
        crumb->addChild(icon("search", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
        crumb->addChild(text(i18n::tr("settings.window.search"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
        crumb->addChild(ui::spacer());
        crumb->addChild(button(
            i18n::tr("settings.window.clear-search"), "x", [this] { clearSearch(); }, ButtonVariant::Ghost,
            Style::controlHeightSm
        ));
      } else {
        const auto& category = domain(m_navigation.location().domain);
        crumb->addChild(button(
            category.title(), category.icon, [this] { navigate({m_navigation.location().domain, {}}); },
            ButtonVariant::Ghost, Style::controlHeightSm
        ));
        crumb->addChild(icon("chevron-right", Style::fontSizeBody, ColorRole::OnSurfaceVariant));
        if (m_appPicker.isOpen()) {
          crumb->addChild(button(
              page("apps").title(), page("apps").icon, [this] { m_appPicker.cancel(); }, ButtonVariant::Ghost,
              Style::controlHeightSm
          ));
          crumb->addChild(icon("chevron-right", Style::fontSizeBody, ColorRole::OnSurfaceVariant));
          crumb->addChild(
              text(i18n::tr("settings.window.choose-app"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
          );
        } else {
          crumb->addChild(text(page(m_navigation.location().page).title(), Style::fontSizeCaption, ColorRole::Primary));
        }
      }
      place(*m_body, std::move(crumb), left, 9);
      scrollTop = 48;
    }
    if (const auto problems = m_config.problems(); !problems.empty()) {
      auto panel = problemPanel(problems, m_layout.width);
      LayoutConstraints constraints;
      constraints.setMaxWidth(m_layout.width);
      const float height = panel->measure(m_surface.renderTarget().renderer(), constraints).height;
      panel->setSize(m_layout.width, height);
      place(*m_body, std::move(panel), left, scrollTop);
      scrollTop += height + 10;
    } else if (m_navigation.query().empty() && atCategory) {
      // Keep scrolling cards below the rounded outline without moving the first card.
      scrollTop = Style::spaceXs;
      contentTop = kBodyPad - scrollTop;
    }
    float scrollBottom = m_bodyHeight;
    if (m_model.displayDirty() && !m_model.displayPreviewing()) {
      auto actions = column(0);
      actions->setSize(m_layout.width, 0);
      m_display.addActions(*actions, m_layout.width);
      scrollBottom -= 82;
      place(*m_body, std::move(actions), left, scrollBottom + 6);
    }
    auto scroll = ui::scrollView({
        .scrollbarVisible = true,
        .viewportPaddingH = kBodyPad,
        .viewportPaddingV = 0,
        .width = m_bodyWidth,
        .height = scrollBottom - scrollTop,
        .configure = [](ScrollView& view) {
          // Only the track is inset, level with the first card. The content still scrolls edge to edge.
          view.setScrollbarInsetV(kBodyPad - Style::spaceXs);
          view.content()->setAlign(FlexAlign::Stretch);
          view.content()->setGap(Style::spaceLg);
        },
    });
    m_scroll = place(*m_body, std::move(scroll), 0, scrollTop);
    auto& content = *m_scroll->content();
    content.setPadding(contentTop, left - kBodyPad, kBodyPad, left - kBodyPad);
    m_pages.build(content, m_restoreFocus);
    if (m_layout.highlight && m_restoreScroll == 0) {
      // Lands around the middle, with the settings next to it in view.
      m_scroll->requestScrollIntoView(m_layout.highlight, m_scroll->height() / 3);
    } else {
      m_scroll->requestScrollToOffset(m_restoreScroll);
    }
    m_navigation.clearSectionTarget();
    m_restoreScroll = 0;
    m_bodyDirty = false;
    m_previewDirty = false;
    m_actionsDirty = true;
  }

  void SettingsWindow::updateActions() {
    m_header.setCanGoBack(m_navigation.canGoBack() || !m_navigation.query().empty() || m_appPicker.isOpen());
    m_pages.updateActions();
    m_toast.sync(
        *m_root, m_surface.renderTarget().renderer(), m_bodyWidth, m_dialogs.editsDraft() ? m_dialogs.body() : nullptr
    );
    m_actionsDirty = false;
  }

  PageHost SettingsWindow::pageHost() {
    return {
        .model = m_model,
        .config = m_config,
        .navigation = m_navigation,
        .dialogs = m_dialogs,
        .toast = m_toast,
        .layout = m_layout,
        .renderer = [this] -> Renderer& { return m_surface.renderTarget().renderer(); },
        .requestLayout = [this] { m_surface.requestLayout(); },
        .requestBody = [this](bool keepScroll) { requestBody(keepScroll); },
        .canRefresh = [this] { return canRefreshConfig(); },
        .refreshActions =
            [this] {
              m_actionsDirty = true;
              m_surface.requestLayout();
            },
        .navigate =
            [this](Location location, std::string highlight) { navigate(std::move(location), std::move(highlight)); },
    };
  }

  std::unique_ptr<Node> SettingsWindow::appIcon(const apps::Application& app, float size) {
    return apps::appIcon(
        app, size, m_surface.renderTarget().renderer(),
        {.theme = m_config.desktop().iconTheme(m_model),
         .bufferScale = m_surface.effectiveBufferScale(),
         .loaded = [this] { m_surface.requestLayout(); }}
    );
  }

  void SettingsWindow::pointer(const PointerEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      if (m_dropdown.onPointerEvent(e)) {
        return;
      }
      if (e.type == PointerEvent::Type::Button && e.pressed) {
        m_dropdown.closeSelectDropdown();
        return;
      }
    }
    if (e.surface != m_surface.wlSurface() || (m_model.displayPreviewing() && !m_dialogs.visible())) {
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
      m_tooltip.schedule(nullptr);
      if (e.pressed && m_keybindCapture.finishing()) {
        m_keybindCapture.stop();
      }
      // Mice report their thumb buttons as either pair. An open dialog or a drag in progress stays put.
      if (const bool goBack = e.button == BTN_SIDE || e.button == BTN_BACK;
          (goBack || e.button == BTN_EXTRA || e.button == BTN_FORWARD)
          && !m_dialogs.isOpen()
          && !m_pickerDialog.isOpen()) {
        if (e.pressed && !m_dispatcher.pointerCaptured()) {
          goBack ? back() : forward();
        }
        return;
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      m_tooltip.schedule(nullptr);
      m_dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
    m_keybindCapture.sync();
  }

  bool SettingsWindow::recordingChord() const {
    const auto* focus = m_dispatcher.focusedArea();
    return focus && focus->capturesAllKeys();
  }

  void SettingsWindow::keyboard(const KeyboardEvent& e) {
    if (e.pressed) {
      m_tooltip.schedule(nullptr);
    }
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_keybindCapture.finishing()) {
      if (!e.pressed) {
        m_keybindCapture.keyReleased(e.key);
        m_keybindCapture.finish();
      }
      return;
    }
    if (m_pickerDialog.isOpen()) {
      if (!e.pressed || !m_pickerDialog.keyPressed(e)) {
        m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
      }
      return;
    }
    const bool wasRecording = recordingChord();
    if (e.pressed && !wasRecording && m_dialogs.keyPressed(e)) {
      return;
    }
    if (wasRecording) {
      if (e.repeat) {
        return;
      }
      if (e.pressed) {
        m_keybindCapture.keyPressed(e.key);
      } else {
        m_keybindCapture.keyReleased(e.key);
      }
    }
    if (e.pressed && !wasRecording && !m_dialogs.isOpen()) {
      if ((e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l)) {
        if (auto* search = m_header.search()) {
          m_dispatcher.setFocus(search->inputArea());
          search->selectAll();
        }
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)) {
        back();
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && KeySymbol::isRight(e.sym)) {
        forward();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && !m_navigation.query().empty()) {
        clearSearch();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && m_appPicker.isOpen()) {
        m_appPicker.cancel();
        return;
      }
      if (KeySymbol::isTab(e.sym)) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab);
        return;
      }
      // Typing with nothing focused starts a search; the key itself is delivered to the field below.
      if (m_dispatcher.focusedArea() == nullptr
          && !m_appPicker.isOpen()
          && e.utf32 != U' '
          && isPlainPrintableKey(e.utf32, e.modifiers, e.preedit)) {
        if (auto* search = m_header.search()) {
          m_dispatcher.setFocus(search->inputArea());
        }
      }
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
    if (wasRecording && !recordingChord()) {
      m_keybindCapture.finish();
    } else {
      m_keybindCapture.sync();
      if (!wasRecording && recordingChord() && e.pressed) {
        m_keybindCapture.keyPressed(e.key);
      }
    }
  }
} // namespace pollen
