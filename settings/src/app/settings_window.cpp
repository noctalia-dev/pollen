#include "app/settings_window.h"

#include "backends/umbriel/store.h"
#include "core/input/key_modifiers.h"
#include "core/log.h"
#include "features/pages/preview.h"
#include "i18n/i18n.h"
#include "platform/decoration.h"
#include "render/render_context.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace pollen {
  namespace {
    using namespace parts;
    constexpr float kHeader = 66;
    constexpr float kBodyPad = Style::spaceLg;
    constexpr float kMaxContentWidth = 1040;

    void empty(Box& n) {
      while (n.children().size() > 1) {
        n.removeChild(n.children().back().get());
      }
    }

    std::unique_ptr<Button>
    navButton(std::string_view title, std::string_view glyph, bool active, std::function<void()> callback) {
      auto b = button(title, glyph, std::move(callback), ButtonVariant::Ghost, Style::controlHeight);
      b->setContentAlign(ButtonContentAlign::Start);
      b->setPadding(Style::spaceSm, Style::spaceMd);
      b->setGlyphSize(Style::fontSizeTitle * 1.125F);
      b->setSelected(active);
      return b;
    }

  } // namespace

  SettingsWindow::SettingsWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)), m_model(readProfile()),
        m_keybindCapture({
            .wayland = m_wayland,
            .surface = m_surface,
            .recordingChord = [this] { return recordingChord(); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
        }),
        m_surface(wayland), m_dropdown(wayland, render),
        m_rules({
            .model = m_model,
            .umbriel = m_umbriel,
            .stashTabFocus = [this] { m_dispatcher.stashTabFocus(); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .clearFeedback = [this] { clearFeedback(); },
            .closePicker = [this] { closePicker(); },
            .requestBody = [this] { requestBody(true); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .saveUmbriel = [this] { return syncConfig(Backend::Umbriel, Operation::Save); },
            .pickerOpen = [this] { return pickerOpen(); },
            .hasRulePicker = [this] { return activeRulePicker().has_value(); },
            .openRuleModal = [this] { m_modal = RuleModal{}; },
            .openRulePickerModal = [this](RuleSection section) { m_modal = RuleModal{.picker = section}; },
            .pickerFocus = [this] -> std::string& { return m_pickerFocus; },
            .pickerQuery = [this] -> std::string& { return m_pickerQuery; },
            .rebuildPicker =
                [this] {
                  m_pickerDirty = true;
                  m_surface.requestLayout();
                },
            .listPicker = [this] -> std::string& { return m_listPicker; },
            .highlight = [this] -> std::string& { return m_highlight; },
            .addEntryActions = [this](
                                   Flex& line, Collection& collection, std::size_t index
                               ) { addEntryActions(line, collection, index); },
            .makeControl = [this](const Setting& field) { return control(field); },
            .addListEditor = [this](Flex& block, const Setting& field) { m_widgets.addListEditor(block, field); },
        }),
        m_display({
            .model = m_model,
            .umbriel = m_umbriel,
            .canPreview = [this] { return !m_umbrielFailure && !pickerOpen(); },
            .invalidateRefresh =
                [this] {
                  if (m_refresh) {
                    m_refresh->staleUmbriel = true;
                  }
                },
            .openPreviewModal =
                [this] {
                  m_modal = DisplayPreviewModal{};
                  m_dispatcher.stashTabFocus();
                  m_dispatcher.setFocus(nullptr);
                  m_pickerFocus = "display-revert";
                  m_pickerDirty = true;
                },
            .closeModal = [this] { closePicker(); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .rebuildBody = [this] { requestBody(true); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .shiftHeld = [this] { return (m_wayland.keyboardModifiers() & KeyMod::Shift) != 0; },
        }),
        m_keybinds({
            .model = m_model,
            .removeKeybind = [this](std::size_t i) { removeKeybind(i); },
            .scratchpadSelect =
                [this](const std::string& target, float width, bool empty, std::function<void(const std::string&)> cb) {
                  return scratchpadSelect(target, width, empty, std::move(cb));
                },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .clearFeedback = [this] { clearFeedback(); },
            .requestBody = [this] { requestBody(true); },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .setFocus = [this](InputArea* area) { m_dispatcher.setFocus(area); },
            .stashTabFocus = [this] { m_dispatcher.stashTabFocus(); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .closePicker = [this] { closePicker(); },
            .saveUmbriel = [this] { return syncConfig(Backend::Umbriel, Operation::Save); },
            .openKeybindModal =
                [this](std::string focusKey) {
                  m_modal = KeybindModal{KeybindModal::View::Keybind};
                  m_pickerFocus = std::move(focusKey);
                },
            .setEditorMode =
                [this](bool manual) {
                  m_modal = KeybindModal{manual ? KeybindModal::View::Text : KeybindModal::View::Keybind};
                },
            .openActionPicker =
                [this](bool release) {
                  m_modal =
                      KeybindModal{release ? KeybindModal::View::ReleaseActions : KeybindModal::View::PressActions};
                  m_pickerQuery.clear();
                  m_pickerDirty = true;
                  m_surface.requestLayout();
                },
            .manualMode = [this] { return activeKeybind() && activeKeybind()->view == KeybindModal::View::Text; },
            .releasePicker =
                [this] { return activeKeybind() && activeKeybind()->view == KeybindModal::View::ReleaseActions; },
            .pickerFocus = [this] -> std::string& { return m_pickerFocus; },
            .rebuildPicker =
                [this] {
                  m_pickerDirty = true;
                  m_surface.requestLayout();
                },
        }),
        m_widgets({
            .model = m_model,
            .dragController = m_widgetDrag,
            .canEditDesktop = [this] { return canEditDesktop(); },
            .saveDesktop = [this] { return syncConfig(Backend::Desktop, Operation::Save); },
            .clearFocus = [this] { m_dispatcher.setFocus(nullptr); },
            .requestBody = [this] { requestBody(true); },
            .openEditor =
                [this](std::string name) {
                  m_dispatcher.stashTabFocus();
                  m_dispatcher.setFocus(nullptr);
                  m_model.selectWidget(std::move(name));
                  m_pickerDirty = true;
                  m_surface.requestLayout();
                },
            .requestLayout = [this] { m_surface.requestLayout(); },
            .feedback = [this](const std::string& msg, Notice kind) { feedback(msg, kind); },
            .commitSetting = [this](const Setting& field) { commitSetting(field); },
            .refreshRule = [this](const std::string& id) { m_rules.refresh(id); },
            .openPickerModal =
                [this](std::string target) {
                  m_modal = WidgetPicker{std::move(target)};
                  m_pickerDirty = true;
                  m_dropdown.closeSelectDropdown();
                  m_dispatcher.setFocus(nullptr);
                  m_surface.requestLayout();
                },
            .closePicker = [this] { closePicker(); },
            .activePickerTarget =
                [this] {
                  const auto* picker = activeWidgetPicker();
                  return picker ? picker->target : std::string{};
                },
            .pickerQuery = [this] -> std::string& { return m_pickerQuery; },
            .setPickerSearch = [this](Input* input) { m_pickerSearch = input; },
            .pickerResults = [this] { return m_pickerResults; },
            .setPickerResults = [this](ScrollView* view) { m_pickerResults = view; },
            .setPickerResultsDirty = [this](bool dirty) { m_pickerResultsDirty = dirty; },
            .listPicker = [this] -> std::string& { return m_listPicker; },
            .newListItem = [this] -> std::string& { return m_newListItem; },
            .highlight = [this] -> std::string& { return m_highlight; },
            .setHighlightNode = [this](Node* node) { m_highlightNode = node; },
            .addSections =
                [this](Flex& content, const std::vector<const Setting*>& fields) { addSections(content, fields); },
        }),
        m_calendar(calendarHost()) {
    std::vector<Monitor> monitors;
    for (const auto& output : wayland.outputs()) {
      if (output.connectorName.empty()) {
        continue;
      }
      Monitor monitor{.name = output.connectorName, .width = output.logicalWidth, .height = output.logicalHeight};
      if (output.logicalWidth > 0 && output.logicalHeight > 0) {
        monitor.position = {output.logicalX, output.logicalY};
      }
      const auto& transforms = setting("output.transform").choices;
      const auto transform = static_cast<std::size_t>(output.effectiveTransform());
      if (transform < transforms.size()) {
        monitor.defaults["output.transform"] = transforms[transform];
      }
      if (output.width > 0 && output.height > 0) {
        monitor.defaults["output.mode"] = std::format("{} × {}", output.width, output.height);
      }
      monitor.defaults["output.scale"] = std::format("{:g}%", output.configuredScale() * 100);
      monitors.push_back(std::move(monitor));
    }
    m_model.setMonitors(std::move(monitors));
    syncConfig(Backend::Umbriel, Operation::Load);
    syncConfig(Backend::Desktop, Operation::Load);
    m_events.start(desktop::ipc::socketPath());
    m_refreshTimer.startRepeating(std::chrono::seconds(3), [this] {
      if (!m_events.connected()) {
        m_events.start(desktop::ipc::socketPath());
      }
      if (m_discoverable && m_expandedSections.contains("bluetooth")) {
        syncDiscoverability();
      }
      if (m_calendar.pending() || calendarVisible()) {
        m_calendar.refresh();
      }
      refreshConfig();
    });
    m_wayland.setOutputChangeCallback([this] { refreshConfig(); });
    // Match the compositor's negotiated decoration mode, not a guessed desktop
    // environment name. Umbriel only advertises the manager in prefer_no_csd mode.
    m_surface.setRoleLifecycleCallbacks(
        [this](xdg_toplevel* role) {
          if (auto* manager = m_wayland.extension<DecorationManager>().manager()) {
            m_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(manager, role);
            static const zxdg_toplevel_decoration_v1_listener listener{
                .configure = [](void* data, zxdg_toplevel_decoration_v1*, std::uint32_t mode) {
                  auto& self = *static_cast<SettingsWindow*>(data);
                  self.m_serverDecorated = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
                  self.m_chromeDirty = true;
                  self.m_surface.requestLayout();
                }
            };
            zxdg_toplevel_decoration_v1_add_listener(m_decoration, &listener, this);
            zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
          }
        },
        [this] {
          m_keybindCapture.stop();
          if (m_decoration) {
            zxdg_toplevel_decoration_v1_destroy(m_decoration);
          }
          m_decoration = nullptr;
        }
    );
    m_widgetDrag.setPreviewAbovePointer(true);
    m_widgetDrag.setDropCallback(
        [this](const std::string& callback, const std::string& payload, const std::string& target) {
          if ((callback != "move-widget" && callback != "move-home-control") || !canEditDesktop()) {
            return;
          }
          auto position = [](std::string_view raw) -> std::pair<std::string, std::size_t> {
            const auto delimiter = raw.find('|');
            if (delimiter == std::string_view::npos) {
              return {};
            }
            const auto indexText = raw.substr(delimiter + 1);
            std::size_t index = 0;
            const auto [end, error] = std::from_chars(indexText.data(), indexText.data() + indexText.size(), index);
            if (error != std::errc{} || end != indexText.data() + indexText.size()) {
              return {};
            }
            return {std::string(raw.substr(0, delimiter)), index};
          };
          const auto [source, from] = position(payload);
          const auto [destination, to] = position(target);
          if (callback == "move-home-control") {
            const auto& field = setting("control_center.home_left");
            if (controlEnabled(field)
                && controlEnabled(setting("control_center.home_right"))
                && m_model.moveHomeControl(source, from, destination, to)) {
              commitSetting(field);
            }
          } else if (m_model.moveWidget(source, from, destination, to)) {
            syncConfig(Backend::Desktop, Operation::Save);
            requestBody(true);
          }
        }
    );
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setDebugName("pollen-settings");
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setScaleChangedCallback([this](auto) {
      m_logoDirty = true;
      m_surface.requestLayout();
    });
    m_surface.setPrepareFrameCallback([this](bool u, bool l) { prepare(u, l); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setHoverChangeCallback([this](InputArea*, InputArea* area) { scheduleTooltip(area); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) {
      if (InputDispatcher::keyboardModality()) {
        scheduleTooltip(focused);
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
        refreshConfig();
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
    m_refresh.reset();
    if (editingCalendar()) {
      m_calendar.discard();
    }
    m_wayland.setOutputChangeCallback({});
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
    resolveSection(initial, {});
    m_location = std::move(initial);
    m_history = {{m_location, {}}};
    if (!m_surface.initialize(
            nullptr,
            {.width = width,
             .height = height,
             .minWidth = 800,
             .minHeight = 580, // Fits every category and the account tile in the sidebar.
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
    applyConfigRefresh();
    const bool resized = m_width != m_surface.width() || m_height != m_surface.height();
    if (resized || m_chromeDirty || !m_root) {
      const bool keepFocus = m_restoreFocus || resized;
      auto focus = keepFocus ? m_dispatcher.captureTabFocus() : InputDispatcher::TabFocusSnapshot{};
      if (resized && m_scroll && !m_bodyDirty) {
        m_restoreScroll = m_scroll->scrollOffset();
      }
      m_width = m_surface.width();
      m_height = m_surface.height();
      rebuildChrome();
      rebuildBody();
      updateActions();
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
        updatePreview();
      }
      if (m_actionsDirty) {
        updateActions();
      }
      if (needsLayout || m_root->layoutDirty()) {
        m_root->layout(renderer);
      }
    }
    if (m_logoDirty) {
      const auto size = static_cast<int>(std::lround(m_logo->width() * m_surface.effectiveBufferScale()));
      setIllustration(renderer, *m_logo, "pollen-mark.svg", size);
      m_logoDirty = false;
    }
    if (m_pickerDirty) {
      buildPicker(renderer);
    } else if (m_pickerResultsDirty && (browsingActions() || activeRulePicker())) {
      refreshOptionResults();
    } else if (m_pickerResultsDirty) {
      m_widgets.refreshPickerResults();
    }
    if (m_colorDirty) {
      buildColorPicker();
    }
    if (m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    if (m_pickerSearch && m_dispatcher.focusedArea() == nullptr) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    }
    m_dispatcher.syncPointerHover();
    updateTooltip(renderer);
  }

  void SettingsWindow::requestBody(bool keepScroll) {
    if (m_widgets.editing()) {
      m_pickerDirty = true;
    }
    m_restoreScroll = keepScroll && m_scroll ? m_scroll->scrollOffset() : 0;
    m_restoreFocus = keepScroll;
    m_bodyDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::clearFeedback() {
    m_toastTimer.stop();
    m_message.clear();
    m_undo = nullptr;
    m_actionsDirty = true;
  }

  void SettingsWindow::feedback(const std::string& msg, Notice kind, std::function<void()> undo) {
    if (!msg.empty()) {
      clearFeedback();
      m_notice = kind;
      m_message = msg;
      m_undo = std::move(undo);
      m_toastTimer.start(std::chrono::milliseconds(m_undo ? 8000 : 3200), [this] {
        clearFeedback();
        m_surface.requestLayout();
      });
    }
    m_actionsDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::present(const std::string& page, const std::string& activationToken) {
    // An open editor keeps its place; the window is only raised.
    if (const auto* target = findPage(page);
        target && std::holds_alternative<std::monostate>(m_modal) && !m_colorEdit) {
      navigate({target->domain, target->id});
    }
    m_wayland.activateSurface(m_surface.wlSurface(), activationToken);
  }

  void SettingsWindow::navigate(Location loc, std::string highlight) {
    m_appPicker.clear();
    m_appCandidate.clear();
    m_widgets.resetSurfaceState();
    m_listPicker.clear();
    if (!m_query.empty()) {
      m_query.clear();
      if (m_search) {
        m_search->setValue("");
      }
    }
    m_highlight = std::move(highlight);
    if (loc.domain != m_location.domain) {
      m_history[m_historyIndex].expanded = std::exchange(m_expandedSections, {});
    }
    resolveSection(loc, m_highlight);
    if (loc != m_location) {
      m_history.resize(m_historyIndex + 1);
      m_history.push_back({loc, {}});
      m_historyIndex = m_history.size() - 1;
    }
    m_location = std::move(loc);
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::showVisit(std::size_t index) {
    const auto& visit = m_history[index];
    if (visit.location.domain != m_location.domain) {
      m_history[m_historyIndex].expanded = std::exchange(m_expandedSections, visit.expanded);
    }
    m_historyIndex = index;
    m_location = visit.location;
    m_highlight.clear();
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::back() {
    if (!m_appPicker.empty()) {
      cancelAppPicker();
      return;
    }
    if (m_widgets.editing()) {
      closePicker();
      return;
    }
    if (!m_query.empty()) {
      clearSearch();
      return;
    }
    if (m_historyIndex > 0) {
      showVisit(m_historyIndex - 1);
    }
  }

  void SettingsWindow::forward() {
    m_appPicker.clear();
    m_appCandidate.clear();
    if (m_historyIndex + 1 >= m_history.size()) {
      return;
    }
    m_query.clear();
    showVisit(m_historyIndex + 1);
  }

  void SettingsWindow::clearSearch() {
    m_query.clear();
    if (m_search) {
      m_search->setValue("");
    }
    m_highlight.clear();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::changeQuery(std::string q) {
    m_searchBatches = 1;
    m_query = std::move(q);
    m_appPicker.clear();
    m_appCandidate.clear();
    m_highlight.clear();
    clearFeedback();
    requestBody();
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildChrome() {
    m_keybindCapture.stop();
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
    m_scroll = nullptr;
    m_toast = nullptr;
    m_tooltip = nullptr;
    m_resetButtons.clear();
    m_display.clearCountdown();
    m_search = nullptr;
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_pickerDirty = pickerOpen();
    m_calendar.preservePasswordField();
    m_colorOverlay = nullptr;
    m_colorDirty = m_colorEdit.has_value();
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    const bool compact = w < 900;
    auto sidebar = column(Style::spaceXs);
    sidebar->setPadding(kBodyPad, Style::spaceMd, Style::spaceMd, Style::spaceMd);
    for (const auto& d : domains()) {
      auto b =
          navButton(d.title(), d.icon, d.id == m_location.domain && !isProfilePage(m_location.page), [this, id = d.id] {
            // A category with its own page opens it directly instead of showing a single tile.
            navigate({id, findPage(id) ? id : std::string{}});
          });
      if (compact) {
        b->setFontSize(Style::fontSizeCaption);
      }
      sidebar->addChild(std::move(b));
    }
    // Fit translated labels while keeping most of a narrow window for the page.
    auto& renderer = m_surface.renderTarget().renderer();
    const float navWidth = sidebar->measure(renderer, LayoutConstraints{}).width;
    const float rail = std::min(w * .30F, std::max(compact ? 192.F : 228.F, navWidth));
    m_root = box(ColorRole::SurfaceContainerLow, w, h);
    m_widgetDrag.setOverlayRoot(m_root.get());
    m_root->setAnimationManager(&m_animations);
    m_root->setPopupContext(&m_dropdown);
    m_dropdown.setParent(
        m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
    );
    auto header = ui::node({.width = w, .height = kHeader});
    m_logo = place(*header, ui::image({.width = 34, .height = 34}), 18, 16);
    m_logoDirty = true;
    auto title =
        text(i18n::tr("settings.window.title"), Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold);
    auto arrows = row(Style::spaceXs);
    auto prev = button("", "chevron-left", [this] { back(); });
    m_backButton = prev.get();
    auto next = button("", "chevron-right", [this] { forward(); });
    next->setEnabled(m_historyIndex + 1 < m_history.size());
    prev->setTooltip(i18n::tr("settings.window.back"));
    next->setTooltip(i18n::tr("settings.window.forward"));
    prev->setSize(36, 38);
    next->setSize(36, 38);
    arrows->addChild(std::move(prev));
    arrows->addChild(std::move(next));
    // Reserve equal space on both sides so search stays centered as the sidebar changes width.
    const float titleX = m_logo->x() + m_logo->width() + Style::spaceSm;
    const float arrowWidth = arrows->measure(renderer, LayoutConstraints{}).width;
    const float leftControls = titleX + arrowWidth + 2 * Style::spaceMd;
    constexpr float minSearchWidth = 240.F;
    title->setMaxWidth((w - minSearchWidth) * .5F - leftControls);
    title->setEllipsize(TextEllipsize::End);
    title->measure(renderer);
    const float modeX = w - (m_serverDecorated ? 54 : 165);
    const float side = std::max(leftControls + title->width(), w - modeX + Style::spaceMd);
    const float titleY = (kHeader - title->height()) * .5F;
    place(*header, std::move(title), titleX, titleY);
    const float searchW = std::min(460.F, w - 2 * side);
    const float searchX = (w - searchW) * .5F;
    const float arrowsX = std::min(rail + Style::spaceSm, searchX - arrowWidth - Style::spaceMd);
    constexpr float controlY = (kHeader - Style::controlHeight) * .5F;
    place(*header, std::move(arrows), arrowsX, controlY);

    auto searchFrame = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceMd,
        .paddingH = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::Surface),
        .styleRadius = Style::radiusLg,
        .width = searchW,
        .height = Style::controlHeight,
    });
    searchFrame->addChild(icon("search", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
    auto input = ui::input({
        .out = &m_search,
        .value = m_query,
        .placeholder = i18n::tr("settings.window.search-placeholder"),
        .font = TextFont{.size = Style::fontSizeBody},
        .controlHeight = Style::controlHeight,
        .horizontalPadding = 0,
        .clearButtonEnabled = true,
        .frameVisible = false,
        .flexGrow = 1,
        .onSubmit =
            [this](const std::string& value) {
              const auto hits = search(value, m_model.keybinds.items(), m_umbriel.writable());
              if (!hits.empty()) {
                const auto& p = page(hits.front().pageId);
                m_keybinds.setFilter(hits.front().keybindQuery);
                navigate({p.domain, p.id}, hits.front().settingId);
              }
            },
        .configure =
            [frame = searchFrame.get()](Input& field) {
              field.setSubmitOnEnter(true);
              field.inputArea()->setTabFocusKey("search");
              field.setOnFocusGain([frame] { frame->setBorder(focusRingColorSpec(), Style::focusRingWidth); });
              field.setOnFocusLoss([frame] { frame->clearBorder(); });
            },
    });
    searchFrame->addChild(std::move(input));
    Flex* keybind = nullptr;
    if (searchW >= 315) {
      searchFrame->addChild(
          ui::row(
              {.out = &keybind,
               .paddingV = Style::spaceXs,
               .paddingH = Style::spaceSm,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
               .styleRadius = Style::radiusMd,
               .visible = m_query.empty()},
              text("Ctrl + F", Style::fontSizeMini, ColorRole::OnSurfaceVariant)
          )
      );
    }
    m_search->setOnChange([this, keybind](const std::string& value) {
      if (keybind) {
        keybind->setVisible(value.empty());
      }
      changeQuery(value);
    });
    place(*header, std::move(searchFrame), searchX, controlY);
    const bool light = isResolvedLightTheme();
    auto mode = button("", light ? "moon" : "sun", [this, light] {
      change(setting("theme.mode"), std::string(light ? "Dark" : "Light"));
    });
    mode->setEnabled(controlEnabled(setting("theme.mode")));
    mode->setTooltip(light ? i18n::tr("settings.window.dark-mode") : i18n::tr("settings.window.light-mode"));
    place(*header, std::move(mode), modeX, controlY);

    if (!m_serverDecorated) {
      auto minimize = button("", "minus", [this] { m_surface.minimize(); });
      auto maximize = button("", "square", [this] { m_surface.toggleMaximized(); });
      auto close = button("", "x", [this] { m_surface.close(); });
      minimize->setTooltip(i18n::tr("settings.window.minimize"));
      maximize->setTooltip(i18n::tr("settings.window.maximize"));
      close->setTooltip(i18n::tr("common.close"));
      for (auto* b : {minimize.get(), maximize.get(), close.get()}) {
        b->setControlHeight(Style::controlHeightSm);
        b->setSize(Style::controlHeightSm, Style::controlHeightSm);
      }
      place(*header, std::move(minimize), w - 116, 17);
      place(*header, std::move(maximize), w - 80, 17);
      place(*header, std::move(close), w - 44, 17);
      // A free area of the header doubles as the client-side title bar.
      auto drag = std::make_unique<InputArea>();
      drag->setSize(std::min(rail, arrowsX), kHeader);
      drag->setOnPress([this](const InputArea::PointerData& press) {
        if (press.pressed && press.button == BTN_LEFT) {
          m_surface.beginMove(press.serial);
        }
      });
      place(*header, std::move(drag), 0, 0);
    }
    place(*m_root, std::move(header), 0, 0);

    m_bodyWidth = w - rail;
    m_bodyHeight = h - kHeader;
    sidebar->setSize(rail, m_bodyHeight);
    sidebar->addChild(ui::spacer());
    addAccount(*sidebar);
    place(*m_root, std::move(sidebar), 0, kHeader);

    // Let the window clip the bottom and right strokes, leaving only the shared edge with the header and sidebar.
    constexpr float stroke = Style::borderWidth;
    m_body = place(*m_root, box(ColorRole::Surface, m_bodyWidth + stroke, m_bodyHeight + stroke), rail, kHeader);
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
    m_discoverable = nullptr;
    m_profileName = nullptr;
    m_profileAvatar = nullptr;
    m_initialsAvatar = nullptr;
    m_highlightNode = nullptr;
    m_layoutPreviews.clear();
    m_resetButtons.clear();
    m_scroll = nullptr;
    empty(*m_body);
    m_contentWidth = std::min(m_bodyWidth - 2 * kBodyPad, kMaxContentWidth);
    const float left = (m_bodyWidth - m_contentWidth) / 2;
    // The first card lines up with the navigation rail.
    float scrollTop = kBodyPad - Style::spaceXs;
    float contentTop = Style::spaceXs;
    const bool atCategory = m_location.page.empty() || m_location.page == m_location.domain;
    if (!m_query.empty() || !atCategory) {
      auto crumb = row(Style::spaceXs);
      crumb->setSize(m_contentWidth, 0);
      if (!m_query.empty()) {
        crumb->addChild(icon("search", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
        crumb->addChild(text(i18n::tr("settings.window.search"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
        crumb->addChild(ui::spacer());
        crumb->addChild(button(
            i18n::tr("settings.window.clear-search"), "x", [this] { clearSearch(); }, ButtonVariant::Ghost,
            Style::controlHeightSm
        ));
      } else {
        const auto& category = domain(m_location.domain);
        crumb->addChild(button(
            category.title(), category.icon, [this] { navigate({m_location.domain, {}}); }, ButtonVariant::Ghost,
            Style::controlHeightSm
        ));
        crumb->addChild(icon("chevron-right", Style::fontSizeBody, ColorRole::OnSurfaceVariant));
        if (!m_appPicker.empty()) {
          crumb->addChild(button(
              page("apps").title(), page("apps").icon, [this] { cancelAppPicker(); }, ButtonVariant::Ghost,
              Style::controlHeightSm
          ));
          crumb->addChild(icon("chevron-right", Style::fontSizeBody, ColorRole::OnSurfaceVariant));
          crumb->addChild(
              text(i18n::tr("settings.window.choose-app"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
          );
        } else {
          crumb->addChild(text(page(m_location.page).title(), Style::fontSizeCaption, ColorRole::Primary));
        }
      }
      place(*m_body, std::move(crumb), left, 9);
      scrollTop = 48;
    }
    if (const float height = addProblems(left, scrollTop, problems()); height > 0) {
      scrollTop += height + 10;
    } else if (m_query.empty() && atCategory) {
      // Keep scrolling cards below the rounded outline without moving the first card.
      scrollTop = Style::spaceXs;
      contentTop = kBodyPad - scrollTop;
    }
    float scrollBottom = m_bodyHeight;
    if (m_model.displayDirty() && !m_model.displayPreviewing()) {
      auto actions = column(0);
      actions->setSize(m_contentWidth, 0);
      m_display.addActions(*actions, m_contentWidth);
      scrollBottom -= 82;
      place(*m_body, std::move(actions), left, scrollBottom + 6);
    }
    auto scroll = ui::scrollView({
        .scrollbarVisible = true,
        .viewportPaddingV = 0,
        .width = m_bodyWidth,
        .height = scrollBottom - scrollTop,
        .configure = [](ScrollView& view) {
          view.setReserveScrollbarGutter(true);
          view.content()->setAlign(FlexAlign::Stretch);
          view.content()->setGap(Style::spaceLg);
        },
    });
    m_scroll = place(*m_body, std::move(scroll), 0, scrollTop);
    auto& content = *m_scroll->content();
    const float inset = left - m_scroll->viewportPaddingH();
    content.setPadding(contentTop, inset - m_scroll->scrollbarGutter(), kBodyPad, inset);
    if (!m_query.empty()) {
      results(content);
    } else if (!m_appPicker.empty()) {
      appPicker(content);
    } else if (m_location.page.empty()) {
      domainHub(content);
    } else {
      detail(content);
    }
    if (m_highlightNode && m_restoreScroll == 0) {
      // Lands around the middle, with the settings next to it in view.
      m_scroll->requestScrollIntoView(m_highlightNode, m_scroll->height() / 3);
    } else {
      m_scroll->requestScrollToOffset(m_restoreScroll);
    }
    m_sectionTarget = nullptr;
    m_restoreScroll = 0;
    m_bodyDirty = false;
    m_previewDirty = false;
    m_actionsDirty = true;
  }

  float SettingsWindow::addProblems(float left, float top, const std::vector<Problem>& problems) {
    if (problems.empty()) {
      return 0;
    }
    const auto ink = colorSpecFromRole(ColorRole::OnErrorContainer);
    auto panel = ui::column({
        .align = FlexAlign::Stretch,
        .paddingV = Style::spaceXs,
        .paddingH = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::ErrorContainer),
        .radius = Style::radiusLg,
        .width = m_contentWidth,
    });
    for (const auto& problem : problems) {
      // Rows grow with wrapped text instead of truncating it; 40 px keeps one-line rows aligned with the buttons.
      auto line =
          ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm, .paddingV = Style::spaceXs, .minHeight = 40});
      line->addChild(ui::glyph({.glyph = "alert-circle", .glyphSize = Style::fontSizeTitle, .color = ink}));
      auto copy = ui::column({.align = FlexAlign::Stretch, .flexGrow = 1});
      auto message = ui::label({
          .text = StringUtils::inlineCodeMarkup(problem.message),
          .font = {.size = Style::fontSizeCaption, .weight = FontWeight::Medium},
          .color = ink,
          .maxLines = 3,
      });
      message->setUseMarkup(true);
      copy->addChild(std::move(message));
      line->addChild(std::move(copy));
      if (problem.discard) {
        line->addChild(button(
            i18n::tr("settings.window.discard"), "", problem.discard, ButtonVariant::Outline, Style::controlHeightSm
        ));
      }
      if (problem.retry) {
        line->addChild(button(
            i18n::tr("settings.window.retry"), "refresh", problem.retry, ButtonVariant::Primary, Style::controlHeightSm
        ));
      }
      panel->addChild(std::move(line));
    }
    LayoutConstraints width;
    width.setMaxWidth(m_contentWidth);
    const float height = panel->measure(m_surface.renderTarget().renderer(), width).height;
    panel->setSize(m_contentWidth, height);
    place(*m_body, std::move(panel), left, top);
    return height;
  }

  void SettingsWindow::updateActions() {
    m_backButton->setEnabled(m_historyIndex > 0 || !m_query.empty() || !m_appPicker.empty());
    for (const auto& [p, reset] : m_resetButtons) {
      const bool can = canResetPage(*p);
      reset->setEnabled(can);
      // In a heading the button also tells that something in the section has changed.
      reset->setVisible(can || !p->inlineSection());
    }
    if (m_toast) {
      m_root->removeChild(m_toast);
      m_toast = nullptr;
    }
    if (!m_message.empty()) {
      const bool editing = editingKeybind() || m_model.ruleDraft || editingCalendar();
      const float w = std::min(450.F, editing ? static_cast<float>(m_width) - 80 : m_bodyWidth - 40);
      auto toast = row(Style::spaceSm);
      toast->setHitTestVisible(m_undo != nullptr);
      if (editing) {
        toast->setZIndex(101);
      }
      toast->setPadding(Style::spaceMd, Style::spaceLg);
      toast->setStyleRadius(10);
      toast->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      toast->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
      switch (m_notice) {
      case Notice::Info:
        toast->addChild(icon("info-circle", Style::fontSizeHeader));
        break;
      case Notice::Success:
        toast->addChild(icon("toast-notice", Style::fontSizeHeader));
        break;
      case Notice::Warning:
        toast->addChild(icon("toast-warning", Style::fontSizeHeader, ColorRole::Error));
        break;
      case Notice::Error:
        toast->addChild(icon("toast-error", Style::fontSizeHeader, ColorRole::Error));
        break;
      }
      auto label = text(m_message, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 3);
      label->setMaxWidth(w - (m_undo ? 140 : 60));
      toast->addChild(std::move(label));
      if (m_undo) {
        auto revert = button(
            i18n::tr("settings.window.undo"), {},
            [this] {
              const auto undo = std::move(m_undo);
              clearFeedback();
              undo();
            },
            ButtonVariant::Outline, Style::controlHeightSm
        );
        revert->inputArea()->setTabFocusKey("undo");
        toast->addChild(std::move(revert));
      }
      toast->layout(m_surface.renderTarget().renderer());
      const auto windowWidth = static_cast<float>(m_width);
      const auto x = editing ? (windowWidth - toast->width()) * .5F : windowWidth - toast->width() - 22;
      const auto height = static_cast<float>(m_height);
      const auto bottom = editing && m_pickerResults ? (height + m_pickerResults->height()) * .5F - 12 : height - 22;
      const auto y = bottom - toast->height();
      m_toast = place(*m_root, std::move(toast), x, y);
    }
    m_actionsDirty = false;
  }

  void SettingsWindow::updatePreview() {
    if (m_profileName) {
      updateIdentity();
    }
    for (auto& [slot, mode] : m_layoutPreviews) {
      empty(*slot);
      slot->addChild(layoutPreview(m_model, mode, slot->width(), slot->height()));
    }
    m_previewDirty = false;
  }

} // namespace pollen
