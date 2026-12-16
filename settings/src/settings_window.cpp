#include "settings_window.h"

#include "core/files/resource_paths.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "decoration.h"
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "preview.h"
#include "render/core/texture_manager.h"
#include "render/render_context.h"
#include "shortcut_inhibit.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui_parts.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <algorithm>
#include <array>
#include <cairo.h>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <ranges>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  namespace {
    using namespace parts;
    constexpr float kRail = 222;
    constexpr float kHeader = 62;
    constexpr float kBodyPad = 26;

    void empty(Box& n) {
      while (n.children().size() > 1) {
        n.removeChild(n.children().back().get());
      }
    }
    std::unique_ptr<Button>
    navButton(std::string_view title, std::string_view glyph, bool active, std::function<void()> callback) {
      auto b = button(title, glyph, std::move(callback), ButtonVariant::Ghost, 43);
      b->setContentAlign(ButtonContentAlign::Start);
      b->setPadding(7, 11);
      b->setStyleRadius(9);
      b->setGlyphSize(20);
      auto colors = Button::defaultPalette(ButtonVariant::Ghost);
      colors.selected = Button::ButtonStateColors{
          colorSpecFromRole(ColorRole::PrimaryContainer), clearColorSpec(), colorSpecFromRole(ColorRole::Primary)
      };
      colors.hover = {
          colorSpecFromRole(ColorRole::SurfaceContainer), clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface)
      };
      b->setCustomPalette(colors);
      b->setSelected(active);
      return b;
    }

    std::unique_ptr<Image> logo(Renderer& renderer) {
      const auto path = paths::assetPath(isResolvedLightTheme() ? "logo-light.png" : "logo-dark.png");
      auto source = std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)>(
          cairo_image_surface_create_from_png(path.c_str()), cairo_surface_destroy
      );
      if (cairo_surface_status(source.get()) != CAIRO_STATUS_SUCCESS) {
        throw std::runtime_error("Cannot load Pollen logo");
      }
      const int w = cairo_image_surface_get_width(source.get()), h = cairo_image_surface_get_height(source.get());
      const auto* data = cairo_image_surface_get_data(source.get());
      const int stride = cairo_image_surface_get_stride(source.get());
      std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w * h * 4));
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          std::uint32_t argb = 0;
          std::memcpy(&argb, data + y * stride + x * 4, 4);
          const auto alpha = (argb >> 24) & 255U;
          auto* out = rgba.data() + static_cast<std::size_t>((y * w + x) * 4);
          for (int channel = 0; channel < 3; ++channel) {
            const auto value = (argb >> (16 - channel * 8)) & 255U;
            out[channel] = static_cast<std::uint8_t>(alpha ? std::min(255U, (value * 255U + alpha / 2) / alpha) : 0);
          }
          out[3] = static_cast<std::uint8_t>(alpha);
        }
      }
      auto image = std::make_unique<Image>();
      image->setSize(34, 34);
      image->setFit(ImageFit::Contain);
      image->setSourceRaw(renderer, rgba.data(), rgba.size(), w, h, w * 4, PixmapFormat::RGBA);
      return image;
    }

    void actionOverlay(Box& card, const std::function<void()>& callback, bool selected = false) {
      auto area = std::make_unique<InputArea>();
      area->setSize(card.width(), card.height());
      area->setFocusable(true);
      area->setTabStop(true);
      area->setAcceptedButtons(InputArea::buttonMask(BTN_LEFT));
      area->setCursorShape(4);
      auto* ptr = area.get();
      auto* bg = &card;
      auto visual = [ptr, bg, selected] {
        const bool over = ptr->hovered();
        bg->setFill(
            selected   ? palette.primaryContainer
                : over ? palette.surfaceContainer
                       : palette.surfaceContainerLow
        );
        bg->setBorder(
            selected                                                    ? palette.primary
                : ptr->focused() && InputDispatcher::keyboardModality() ? palette.secondary
                                                                        : withAlpha(palette.outlineVariant, .4F),
            selected || ptr->focused() ? 1.5F : 1.F
        );
      };
      area->setOnEnter([visual](const auto&) { visual(); });
      area->setOnLeave(visual);
      area->setOnFocusGain(visual);
      area->setOnFocusLoss(visual);
      area->setOnKeyboardModalityChange(visual);
      area->setOnClick([callback](const auto&) { callback(); });
      area->setOnKeyDown([callback](const auto& key) {
        if (key.sym == XKB_KEY_Return || key.sym == XKB_KEY_space) {
          callback();
        }
      });
      card.addChild(std::move(area));
      visual();
    }

    std::string valueLabel(const Setting& s, int n) {
      if (s.unit == " × 0.1 px") {
        return std::format("{:.1f} px", n / 10.0);
      }
      if (s.unit == " × 0.01 px") {
        return std::format("{:.2f} px", n / 100.0);
      }
      if (s.unit == " × 0.01") {
        return std::format("{:.2f}", n / 100.0);
      }
      return std::to_string(n) + s.unit;
    }
  } // namespace

  SettingsWindow::SettingsWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, std::function<void(bool)> theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)), m_surface(wayland),
        m_dropdown(wayland, render) {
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
          stopShortcutRecording();
          if (m_decoration) {
            zxdg_toplevel_decoration_v1_destroy(m_decoration);
          }
          m_decoration = nullptr;
        }
    );
    m_widgetDrag.setDropCallback(
        [this](const std::string& callback, const std::string& payload, const std::string& target) {
          if (callback != "move-widget") {
            return;
          }
          auto position = [](std::string_view raw) -> std::pair<std::string, std::size_t> {
            const auto delimiter = raw.find('|');
            if (delimiter == std::string_view::npos) {
              return {};
            }
            return {
                std::string(raw.substr(0, delimiter)),
                static_cast<std::size_t>(std::stoul(std::string(raw.substr(delimiter + 1))))
            };
          };
          const auto [source, from] = position(payload);
          const auto [destination, to] = position(target);
          if (m_model.moveWidget(source, from, destination, to)) {
            requestBody(true);
          }
        }
    );
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setDebugName("pollen-settings");
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setScaleChangedCallback([this](auto) { m_surface.requestLayout(); });
    m_surface.setPrepareFrameCallback([this](bool u, bool l) { prepare(u, l); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) {
      if (m_recordingSession && !recordingChord()) {
        stopShortcutRecording();
      }
      if (m_scroll && focused && InputDispatcher::keyboardModality()) {
        for (auto* n = static_cast<Node*>(focused); n; n = n->parent()) {
          if (n == m_scroll->content()) {
            m_scroll->requestScrollIntoView(focused);
            m_surface.requestLayout();
            break;
          }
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
        syncShortcutRecording();
      } else {
        if (recordingChord()) {
          m_dispatcher.setFocus(nullptr);
        }
        stopShortcutRecording();
        if (!m_dropdown.isSelectDropdownOpen()) {
          m_dispatcher.cancelPointerCapture();
        }
      }
    });
    m_wayland.setKeyboardModifiersCallback([this](std::uint32_t) {
      if (m_finishingChord) {
        finishShortcutRecording();
      }
    });
  }

  SettingsWindow::~SettingsWindow() {
    stopShortcutRecording();
    m_wayland.setKeyboardModifiersCallback({});
    m_wayland.setKeyboardFocusCallback({});
    m_wayland.setKeyboardEventCallback({});
    m_wayland.setPointerEventCallback({});
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocusChangeCallback({});
    m_dispatcher.setSceneRoot(nullptr);
    m_dispatcher.setTextInputContext(nullptr, nullptr);
    m_surface.setSceneRoot(nullptr);
    m_root.reset();
  }

  bool SettingsWindow::open(std::uint32_t width, std::uint32_t height) {
    if (!m_surface.initialize(
            nullptr,
            {.width = width,
             .height = height,
             .minWidth = 800,
             .minHeight = 530,
             .title = "Settings",
             .appId = "dev.noctalia.Pollen.Settings"}
        )) {
      return false;
    }
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_textInput);
    return true;
  }

  void SettingsWindow::startAt(std::string_view pageId) {
    const auto& p = page(pageId);
    navigate({p.domain, p.id});
  }

  void SettingsWindow::pointer(const PointerEvent& e) {
    if (m_dropdown.onPointerEvent(e)) {
      return;
    }
    if (e.surface != m_surface.wlSurface()) {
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
      if (e.pressed && m_finishingChord) {
        stopShortcutRecording();
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      m_dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
    syncShortcutRecording();
  }

  bool SettingsWindow::recordingChord() const {
    const auto* focus = m_dispatcher.focusedArea();
    return focus && focus->capturesAllKeys();
  }

  void SettingsWindow::syncShortcutRecording() {
    // The mirrored UI library marks its recorder as capturing all keys only
    // while it is listening. Never inhibit shortcuts for ordinary text fields.
    if (m_finishingChord
        || !recordingChord()
        || m_recordingSession
        || m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    m_recordingSession = true;
    m_shortcutsInhibitor =
        m_wayland.extension<ShortcutInhibitManager>().inhibit(m_surface.wlSurface(), m_wayland.seat());
    if (!m_shortcutsInhibitor) {
      feedback("Reserved shortcuts may need to be entered manually on this compositor.");
      return;
    }
    static const zwp_keyboard_shortcuts_inhibitor_v1_listener listener{
        .active =
            [](void* data, zwp_keyboard_shortcuts_inhibitor_v1*) {
              auto& self = *static_cast<SettingsWindow*>(data);
              if (!self.m_finishingChord) {
                self.m_shortcutTimer.stop();
              }
            },
        .inactive =
            [](void* data, zwp_keyboard_shortcuts_inhibitor_v1*) {
              static_cast<SettingsWindow*>(data)->shortcutInhibitionUnavailable();
            }
    };
    zwp_keyboard_shortcuts_inhibitor_v1_add_listener(m_shortcutsInhibitor, &listener, this);
    // Some compositors can decline the request (e.g. via a window rule)
    // without an initial inactive event. Don't wait indefinitely.
    m_shortcutTimer.start(std::chrono::seconds(1), [this] { shortcutInhibitionUnavailable(); });
  }

  void SettingsWindow::stopShortcutRecording() {
    m_shortcutTimer.stop();
    if (m_shortcutsInhibitor) {
      zwp_keyboard_shortcuts_inhibitor_v1_destroy(m_shortcutsInhibitor);
      m_shortcutsInhibitor = nullptr;
    }
    m_recordingSession = false;
    m_finishingChord = false;
    m_recordedKeys.clear();
  }

  void SettingsWindow::finishShortcutRecording() {
    // The recorder commits on key-down. Keep the inhibitor until key-up and
    // modifier release, so a Super tap or release binding cannot fire.
    if (!m_shortcutsInhibitor || (m_recordedKeys.empty() && m_wayland.keyboardModifiers() == 0)) {
      stopShortcutRecording();
    } else if (!m_finishingChord) {
      m_finishingChord = true;
      m_wayland.stopKeyRepeat();
      // Bound the release wait if a keyboard is disconnected mid-chord.
      m_shortcutTimer.start(std::chrono::seconds(3), [this] { stopShortcutRecording(); });
    }
  }

  void SettingsWindow::shortcutInhibitionUnavailable() {
    if (recordingChord()) {
      m_dispatcher.setFocus(nullptr);
      feedback("Compositor shortcut capture is unavailable. Enter reserved shortcuts manually.");
    }
    stopShortcutRecording();
  }

  void SettingsWindow::keyboard(const KeyboardEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_finishingChord) {
      if (!e.pressed) {
        m_recordedKeys.erase(e.key);
        finishShortcutRecording();
      }
      return;
    }
    if (!m_pickerTarget.empty() && e.pressed) {
      if (e.sym == XKB_KEY_Escape) {
        closeWidgetPicker();
        return;
      }
      if (e.sym == XKB_KEY_Tab || e.sym == XKB_KEY_ISO_Left_Tab) {
        if (m_pickerOverlay) {
          m_dispatcher.cycleTabFocusInSubtree(m_pickerOverlay, (e.modifiers & KeyMod::Shift) != 0);
        }
        return;
      }
      if ((e.modifiers & KeyMod::Ctrl) && e.sym == XKB_KEY_f && m_pickerSearch) {
        m_dispatcher.setFocus(m_pickerSearch->inputArea());
        return;
      }
    }
    const bool wasRecording = recordingChord();
    if (wasRecording) {
      if (e.repeat) {
        return;
      }
      if (e.pressed) {
        m_recordedKeys.insert(e.key);
      } else {
        m_recordedKeys.erase(e.key);
      }
    }
    if (e.pressed && !wasRecording) {
      if ((e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l)) {
        if (m_search) {
          m_dispatcher.setFocus(m_search->inputArea());
          m_search->selectAll();
        }
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && e.sym == XKB_KEY_Left) {
        back();
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && e.sym == XKB_KEY_Right) {
        forward();
        return;
      }
      if (e.sym == XKB_KEY_Escape && !m_query.empty()) {
        clearSearch();
        return;
      }
      if (e.sym == XKB_KEY_Escape && !m_appPicker.empty()) {
        cancelAppPicker();
        return;
      }
      if (e.sym == XKB_KEY_Escape && m_editBinding) {
        cancelBinding();
        return;
      }
      if (e.sym == XKB_KEY_Escape && !m_widgetEditor.empty()) {
        closeWidgetEditor();
        return;
      }
      if (e.sym == XKB_KEY_Tab || e.sym == XKB_KEY_ISO_Left_Tab) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab);
        return;
      }
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
    if (wasRecording && !recordingChord()) {
      finishShortcutRecording();
    } else {
      syncShortcutRecording();
      if (!wasRecording && recordingChord() && e.pressed) {
        m_recordedKeys.insert(e.key);
      }
    }
  }

  void SettingsWindow::prepare(bool, bool needsLayout) {
    if (!m_surface.width() || !m_surface.height()) {
      return;
    }
    auto& renderer = m_surface.renderTarget().renderer();
    if (!m_render.makeCurrent(m_surface.renderTarget())) {
      return;
    }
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
    if (m_pickerDirty) {
      buildWidgetPicker();
    } else if (m_pickerResultsDirty) {
      refreshWidgetPickerResults();
    }
    if (m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    if (m_pickerSearch && m_dispatcher.focusedArea() == nullptr) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    }
    m_dispatcher.syncPointerHover();
  }

  void SettingsWindow::requestBody(bool keepScroll) {
    m_restoreScroll = keepScroll && m_scroll ? m_scroll->scrollOffset() : 0;
    m_restoreFocus = keepScroll;
    m_bodyDirty = true;
    m_surface.requestLayout();
  }
  void SettingsWindow::feedback(std::string msg) {
    if (!msg.starts_with("Preview updated") && msg != "Rule edited.") {
      m_message = std::move(msg);
      m_toastTimer.start(std::chrono::milliseconds(3200), [this] {
        m_message.clear();
        m_actionsDirty = true;
        m_surface.requestLayout();
      });
    }
    m_actionsDirty = true;
    m_surface.requestLayout();
  }
  void SettingsWindow::navigate(Location loc, std::string highlight) {
    m_appPicker.clear();
    m_appCandidate.clear();
    m_editBinding = false;
    m_widgetEditor.clear();
    m_listPicker.clear();
    m_addBar = false;
    m_renameBar = false;
    m_confirmRemoveBar = false;
    m_addMonitor = false;
    if (!m_query.empty()) {
      m_query.clear();
      if (m_search) {
        m_search->setValue("");
      }
    }
    m_highlight = std::move(highlight);
    if (!m_highlight.empty()) {
      const auto& target = setting(m_highlight);
      if (target.advanced) {
        m_showAdvanced = true;
      }

      if (loc.page == "panels" || loc.page == "dock") {
        m_surfaceGroups[loc.page] = target.group;
      }
    }
    if (loc != m_location) {
      m_history.resize(m_historyIndex + 1);
      m_history.push_back(loc);
      m_historyIndex = m_history.size() - 1;
    }
    m_location = std::move(loc);
    m_message.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::back() {
    if (!m_appPicker.empty()) {
      cancelAppPicker();
      return;
    }
    if (m_editBinding) {
      cancelBinding();
      return;
    }
    if (!m_widgetEditor.empty()) {
      closeWidgetEditor();
      return;
    }
    if (!m_query.empty()) {
      clearSearch();
      return;
    }
    if (m_historyIndex == 0) {
      return;
    }
    m_location = m_history[--m_historyIndex];
    m_highlight.clear();
    m_message.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::forward() {
    m_appPicker.clear();
    m_appCandidate.clear();
    if (m_historyIndex + 1 >= m_history.size()) {
      return;
    }
    m_query.clear();
    m_location = m_history[++m_historyIndex];
    m_highlight.clear();
    m_message.clear();
    m_chromeDirty = true;
    requestBody();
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
    m_query = std::move(q);
    m_appPicker.clear();
    m_appCandidate.clear();
    m_highlight.clear();
    m_message.clear();
    requestBody();
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildChrome() {
    stopShortcutRecording();
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
    m_scroll = nullptr;
    m_toast = nullptr;
    m_resetButton = nullptr;
    m_countdown = nullptr;
    m_search = nullptr;
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_pickerDirty = !m_pickerTarget.empty();
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    const float rail = w < 900 ? 188 : kRail;
    m_root = box(palette.surface, w, h);
    m_widgetDrag.setOverlayRoot(m_root.get());
    m_root->setAnimationManager(&m_animations);
    m_root->setPopupContext(&m_dropdown);
    m_dropdown.setParent(
        m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
    );
    auto header = box(palette.surfaceContainerLow, w, kHeader);
    place(*header, logo(m_surface.renderTarget().renderer()), 16, 13);
    place(*header, text("Settings", 20, ColorRole::OnSurface, FontWeight::SemiBold), 57, 18);
    auto arrows = row(4);
    auto prev = button("", "chevron-left", [this] { back(); });
    prev->setEnabled(m_historyIndex > 0 || !m_appPicker.empty() || m_editBinding || !m_widgetEditor.empty());
    auto next = button("", "chevron-right", [this] { forward(); });
    next->setEnabled(m_historyIndex + 1 < m_history.size());
    prev->setTooltip("Go back (Alt+Left)");
    next->setTooltip("Go forward (Alt+Right)");
    prev->setSize(36, 38);
    next->setSize(36, 38);
    arrows->addChild(std::move(prev));
    arrows->addChild(std::move(next));
    place(*header, std::move(arrows), rail + 10, 12);

    const float searchW = std::min(405.F, w - rail - (m_serverDecorated ? 170.F : 240.F));
    auto searchFrame = box(palette.surfaceContainer, searchW, 40, 9);
    place(*searchFrame, icon("search", 17, ColorRole::OnSurfaceVariant), 12, 12);
    auto input = std::make_unique<Input>();
    input->setValue(m_query);
    input->setPlaceholder("Search settings");
    input->setFrameVisible(false);
    input->setClearButtonEnabled(true);
    input->setFontSize(14);
    input->setControlHeight(38);
    input->setSize(searchW - 42, 38);
    input->setOnChange([this](const std::string& value) { changeQuery(value); });
    input->setSubmitOnEnter(true);
    input->setOnSubmit([this](const std::string& value) {
      const auto hits = search(value);
      if (!hits.empty()) {
        const auto& p = page(hits.front().pageId);
        m_bindingFilter = hits.front().bindingQuery;
        m_bindingGroup = "All";
        navigate({p.domain, p.id}, hits.front().settingId);
      }
    });
    input->inputArea()->setTabFocusKey("search");
    m_search = place(*searchFrame, std::move(input), 35, 1);
    place(*header, std::move(searchFrame), rail + 104, 11);
    if (w >= 920) {
      place(*header, text("Ctrl + F", 12, ColorRole::OnSurfaceVariant), rail + 114 + searchW, 23);
    }

    if (!m_serverDecorated) {
      auto minimize = button("", "minus", [this] { m_surface.minimize(); });
      auto maximize = button("", "square", [this] { m_surface.toggleMaximized(); });
      auto close = button("", "x", [this] { m_surface.close(); });
      minimize->setTooltip("Minimize");
      maximize->setTooltip("Maximize / restore");
      close->setTooltip("Close");
      for (auto* b : {minimize.get(), maximize.get(), close.get()}) {
        b->setSize(32, 36);
      }
      place(*header, std::move(minimize), w - 116, 13);
      place(*header, std::move(maximize), w - 80, 13);
      place(*header, std::move(close), w - 44, 13);
      // A free area of the header doubles as the client-side title bar.
      auto drag = std::make_unique<InputArea>();
      drag->setSize(rail, kHeader);
      drag->setOnPress([this](const InputArea::PointerData& press) {
        if (press.pressed && press.button == BTN_LEFT) {
          m_surface.beginMove(press.serial);
        }
      });
      place(*header, std::move(drag), 0, 0);
    }
    place(*m_root, std::move(header), 0, 0);
    place(*m_root, box(withAlpha(palette.outlineVariant, .22F), w, 1), 0, kHeader);

    auto railBox = box(palette.surfaceContainerLow, rail, h - kHeader);
    auto nav = column(8);
    nav->setSize(rail - 24, 0);
    nav->addChild(text("POLLEN DESKTOP", 11, ColorRole::OnSurfaceVariant, FontWeight::SemiBold));
    nav->addChild(navButton("Overview", "home", m_location.domain.empty(), [this] { navigate({}); }));
    auto section = column(5);
    section->setPadding(12, 0, 0, 0);
    section->addChild(text("SETTINGS", 11, ColorRole::OnSurfaceVariant, FontWeight::Medium));
    for (const auto& d : domains()) {
      auto b = navButton(d.title, d.icon, d.id == m_location.domain, [this, id = d.id] { navigate({id, {}}); });
      if (rail < 200) {
        b->setFontSize(12);
      }
      section->addChild(std::move(b));
    }
    nav->addChild(std::move(section));
    place(*railBox, std::move(nav), 12, 22);

    auto advanced = parts::row(9);
    advanced->setSize(rail - 26, 0);
    advanced->addChild(icon("adjustments-horizontal", 16, ColorRole::OnSurfaceVariant));
    auto label = text("Advanced", 13, ColorRole::OnSurfaceVariant, FontWeight::Medium);
    label->setFlexGrow(1);
    advanced->addChild(std::move(label));
    auto toggle = std::make_unique<Toggle>();
    toggle->setToggleSize(ToggleSize::Small);
    toggle->setCheckedImmediate(m_showAdvanced);
    toggle->setOnChange([this](bool show) {
      m_showAdvanced = show;
      m_highlight.clear();
      requestBody(true);
    });
    advanced->addChild(std::move(toggle));
    place(*railBox, std::move(advanced), 13, h - kHeader - 36);
    place(*m_root, std::move(railBox), 0, kHeader + 1);
    place(*m_root, box(withAlpha(palette.outlineVariant, .22F), 1, h - kHeader), rail, kHeader + 1);

    m_bodyWidth = w - rail - 1;
    m_bodyHeight = h - kHeader - 1;
    m_body = place(*m_root, box(palette.surface, m_bodyWidth, m_bodyHeight), rail + 1, kHeader + 1);

    m_surface.setSceneRoot(m_root.get());
    m_dispatcher.setSceneRoot(m_root.get());
    m_chromeDirty = false;
    m_bodyDirty = true;
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildBody() {
    if (!m_finishingChord) {
      stopShortcutRecording();
    }
    m_widgetDrag.cancel();
    m_dropdown.closeSelectDropdown();
    m_preview = nullptr;
    m_previewKind.clear();
    m_highlightNode = nullptr;
    m_layoutPreviews.clear();
    m_resetButton = nullptr;
    m_countdown = nullptr;
    m_scroll = nullptr;
    empty(*m_body);
    auto crumb = row(5);
    crumb->setSize(m_bodyWidth - 2 * kBodyPad, 0);
    if (!m_query.empty()) {
      crumb->addChild(icon("search", 16, ColorRole::OnSurfaceVariant));
      crumb->addChild(text("Search", 13, ColorRole::OnSurfaceVariant));
      spacer(*crumb);
      crumb->addChild(button("Clear search", "x", [this] { clearSearch(); }, ButtonVariant::Ghost, 30));
    } else {
      crumb->addChild(button("Overview", "home", [this] { navigate({}); }, ButtonVariant::Ghost, 30));
      if (!m_location.domain.empty()) {
        crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
        crumb->addChild(button(
            domain(m_location.domain).title, domain(m_location.domain).icon,
            [this] { navigate({m_location.domain, {}}); }, ButtonVariant::Ghost, 30
        ));
      }
      if (!m_location.page.empty()) {
        crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
        if (!m_appPicker.empty()) {
          crumb->addChild(
              button("Default apps & files", "folder", [this] { cancelAppPicker(); }, ButtonVariant::Ghost, 30)
          );
          crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
          crumb->addChild(text("Choose app", 13, ColorRole::OnSurfaceVariant));
        } else {
          crumb->addChild(text(page(m_location.page).title, 13, ColorRole::OnSurfaceVariant));
        }
      }
    }
    place(*m_body, std::move(crumb), kBodyPad, 9);

    m_contentWidth = m_bodyWidth - 2 * kBodyPad - 10;
    float scrollTop = 46;
    if (m_model.displayDirty() || m_model.displayPreviewing()) {
      auto actions = column(0);
      actions->setSize(m_contentWidth, 0);
      addDisplayActions(*actions);
      place(*m_body, std::move(actions), kBodyPad, 46);
      scrollTop += 112;
    }
    auto scroll = std::make_unique<ScrollView>();
    scroll->setScrollbarVisible(true);
    scroll->setReserveScrollbarGutter(true);
    scroll->setSize(m_bodyWidth - 2 * kBodyPad + 10, m_bodyHeight - scrollTop - 4);
    scroll->content()->setAlign(FlexAlign::Stretch);
    scroll->content()->setGap(18);
    m_scroll = place(*m_body, std::move(scroll), kBodyPad, scrollTop);
    auto& content = *m_scroll->content();
    content.setPadding(4, 1, 26, 1);
    if (!m_query.empty()) {
      results(content);
    } else if (!m_appPicker.empty()) {
      appPicker(content);
    } else if (m_editBinding) {
      bindingEditor(content);
    } else if (!m_widgetEditor.empty()) {
      widgetEditor(content);
    } else if (m_location.domain.empty()) {
      home(content);
    } else if (m_location.page.empty()) {
      domainHub(content);
    } else {
      detail(content);
    }
    if (m_highlightNode && m_restoreScroll == 0) {
      m_scroll->requestScrollIntoView(m_highlightNode);
    } else {
      m_scroll->requestScrollToOffset(m_restoreScroll);
    }
    m_restoreScroll = 0;
    m_bodyDirty = false;
    m_previewDirty = false;
    m_actionsDirty = true;
  }

  void SettingsWindow::updateActions() {
    if (m_resetButton) {
      m_resetButton->setEnabled(m_model.changedCount(m_location.page) > 0);
    }
    if (m_toast) {
      m_root->removeChild(m_toast);
      m_toast = nullptr;
    }
    if (!m_message.empty()) {
      const float w = std::min(450.F, m_bodyWidth - 40);
      auto toast = box(palette.surfaceContainerHigh, w, 72, 12);
      toast->setBorder(withAlpha(palette.outlineVariant, .6F), 1);
      toast->setHitTestVisible(false);
      place(*toast, icon("info-circle", 20), 14, 14);
      auto label = text(m_message, 13, ColorRole::OnSurface, FontWeight::Medium, 0);
      label->setMaxWidth(w - 56);
      place(*toast, std::move(label), 44, 14);
      m_toast =
          place(*m_root, std::move(toast), static_cast<float>(m_width) - w - 22, static_cast<float>(m_height) - 94);
    }
    m_actionsDirty = false;
  }

  void SettingsWindow::addDisplayActions(Flex& content) {
    if (!m_model.displayDirty() && !m_model.displayPreviewing()) {
      return;
    }
    auto panel = card(12, 8);
    panel->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    auto line = row(12);
    line->addChild(icon("device-desktop", 22));
    auto copy = column(4);
    copy->setFlexGrow(1);
    if (m_model.displayPreviewing()) {
      copy->addChild(text("Keep these display changes?", 15, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      auto label = text(
          std::format("Reverting in {} seconds.", m_seconds), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      );
      m_countdown = label.get();
      copy->addChild(std::move(label));
    } else {
      copy->addChild(text("Display changes ready to preview", 15, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      copy->addChild(text("Review before keeping changes.", 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    line->addChild(std::move(copy));
    auto actions = row(6);
    if (m_model.displayPreviewing()) {
      actions->addChild(button("Revert", "arrow-back-up", [this] { revertDisplays(); }, ButtonVariant::Outline, 34));
      actions->addChild(button("Keep changes", "check", [this] { keepDisplays(); }, ButtonVariant::Primary, 34));
    } else {
      actions->addChild(button(
          "Discard", "x",
          [this] {
            m_model.discardDisplayDraft();
            feedback("Display draft discarded.");
            requestBody(true);
          },
          ButtonVariant::Ghost, 34
      ));
      actions->addChild(button("Preview", "device-desktop", [this] { previewDisplays(); }, ButtonVariant::Primary, 34));
    }
    panel->addChild(std::move(line));
    panel->addChild(std::move(actions));
    content.addChild(std::move(panel));
  }

  void
  SettingsWindow::addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle) {
    auto heading = column(7);
    heading->addChild(text(eyebrow, 11, ColorRole::Primary, FontWeight::Bold));
    auto titleRow = row(12);
    auto titleLabel = text(title, 29, ColorRole::OnSurface, FontWeight::SemiBold, 0);
    titleLabel->setFlexGrow(1);
    titleRow->addChild(std::move(titleLabel));
    if (!m_location.page.empty()
        && m_location.page != "displays"
        && m_query.empty()
        && m_appPicker.empty()
        && !m_editBinding
        && m_widgetEditor.empty()) {
      auto reset = button(
          "Reset page", "refresh",
          [this] {
            m_model.resetPage(m_location.page);
            m_ruleIndex = 0;
            if (m_location.page == "appearance") {
              synchronizeTheme();
            }
            feedback("Page restored to sample defaults.");
            requestBody(true);
          },
          ButtonVariant::Ghost, 34
      );
      reset->setEnabled(m_model.changedCount(m_location.page) > 0);
      m_resetButton = reset.get();
      titleRow->addChild(std::move(reset));
    }
    heading->addChild(std::move(titleRow));
    heading->addChild(text(subtitle, 14, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3));
    content.addChild(std::move(heading));
  }

  void SettingsWindow::home(Flex& content) {
    addTitle(content, "POLLEN DESKTOP", "Your desktop", "Personalize how your desktop looks, feels and works.");
    auto feature = card(14, 10);
    auto featureRow = row(18);
    const float illustrationW = std::clamp(m_contentWidth * .32F, 170.F, 270.F);
    auto copy = column(7);
    copy->setFlexGrow(1);
    copy->addChild(text("Desktop at a glance", 18, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    copy->addChild(text(
        selected(m_model, "theme.mode") + " mode  ·  " + selected(m_model, "layout.mode") + " layout", 14,
        ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
    ));
    auto links = row(8);
    links->setWrap(true);
    links->addChild(
        button("Customize", "palette", [this] { navigate({"personal", "appearance"}); }, ButtonVariant::Outline, 34)
    );
    links->addChild(
        button("Window layouts", "layout-grid", [this] { navigate({"workflow", "layout"}); }, ButtonVariant::Ghost, 34)
    );
    copy->addChild(std::move(links));
    featureRow->addChild(std::move(copy));
    featureRow->addChild(desktopPreview(m_model, "layout", illustrationW, 108));
    feature->addChild(std::move(featureRow));
    content.addChild(std::move(feature));

    auto quick = column(8);
    quick->addChild(text("Quick access", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    auto shortcutsRow = row(8);
    shortcutsRow->setWrap(true);
    for (std::string_view id : {"appearance", "displays", "shortcuts", "panels"}) {
      const auto& p = page(id);
      auto b = button(
          p.id == "shortcuts"    ? "Shortcuts"
              : p.id == "panels" ? "Panels"
                                 : p.title,
          p.icon, [this, loc = Location{p.domain, p.id}] { navigate(loc); }, ButtonVariant::Outline, 40
      );
      b->setFlexGrow(1);
      b->setFontSize(13);
      b->setGlyphSize(18);
      shortcutsRow->addChild(std::move(b));
    }
    quick->addChild(std::move(shortcutsRow));
    content.addChild(std::move(quick));
    auto explore = column(10);
    explore->addChild(text("Explore settings", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    const auto& ds = domains();
    const std::size_t cols = m_contentWidth >= 740 ? 3 : 2;
    const float tileW = (m_contentWidth - static_cast<float>(cols - 1) * 10 - 6) / static_cast<float>(cols);
    for (std::size_t i = 0; i < ds.size(); i += cols) {
      auto band = row(10);
      for (std::size_t j = i; j < std::min(i + cols, ds.size()); ++j) {
        const auto& d = ds[j];
        auto tile = box(palette.surfaceContainerLow, tileW, 135, 12);
        auto glyphBox = box(withAlpha(palette.primary, .13F), 36, 36, 9);
        place(*glyphBox, icon(d.icon, 21), 8, 7);
        place(*tile, std::move(glyphBox), 13, 12);
        place(*tile, icon("chevron-right", 17, ColorRole::OnSurfaceVariant), tileW - 28, 21);
        auto title = text(d.title, 16, ColorRole::OnSurface, FontWeight::SemiBold, 0);
        title->setMaxWidth(tileW - 26);
        place(*tile, std::move(title), 13, 57);
        auto description = text(d.summary, 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        description->setMaxWidth(tileW - 26);
        place(*tile, std::move(description), 13, 83);
        actionOverlay(*tile, [this, id = d.id] { navigate({id, {}}); });
        band->addChild(std::move(tile));
      }
      explore->addChild(std::move(band));
    }
    content.addChild(std::move(explore));
  }

  void SettingsWindow::addPageCard(Flex& parent, const Page& p) {
    const float w = m_contentWidth - 2;
    auto tile = box(palette.surfaceContainerLow, w, 88, 12);
    auto glyphBox = box(withAlpha(palette.primary, .12F), 43, 43, 10);
    place(*glyphBox, icon(p.icon, 23), 10, 10);
    place(*tile, std::move(glyphBox), 14, 21);
    auto title = text(p.title, 16, ColorRole::OnSurface, FontWeight::SemiBold, 0);
    title->setMaxWidth(w - 112);
    place(*tile, std::move(title), 70, 15);
    auto desc = text(p.summary, 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
    desc->setMaxWidth(w - 112);
    place(*tile, std::move(desc), 70, 41);
    place(*tile, icon("chevron-right", 21, ColorRole::OnSurfaceVariant), w - 35, 32);
    actionOverlay(*tile, [this, loc = Location{p.domain, p.id}] { navigate(loc); });
    parent.addChild(std::move(tile));
  }
  void SettingsWindow::domainHub(Flex& content) {
    const auto& d = domain(m_location.domain);
    addTitle(content, "EXPLORE SETTINGS", d.title, d.summary);
    if (d.id == "personal") {
      for (const auto& [heading, ids] : std::vector<std::pair<std::string, std::vector<std::string>>>{
               {"Visual identity", {"appearance", "wallpaper"}},
               {"Desktop surfaces",
                {"panels", "dock", "desktop-widgets", "floating-panels", "control-center", "desktop"}},
               {"Desktop experience", {"notifications", "login"}}
           }) {
        content.addChild(text(heading, 16, ColorRole::OnSurface, FontWeight::SemiBold));
        for (const auto& id : ids) {
          addPageCard(content, page(id));
        }
      }
    } else {
      for (const auto& p : pages()) {
        if (p.domain == d.id) {
          addPageCard(content, p);
        }
      }
    }
  }
  void SettingsWindow::results(Flex& content) {
    auto hits = search(m_query);
    addTitle(content, "FIND A SETTING", "Search results", std::format("{} matches for “{}”", hits.size(), m_query));
    if (hits.empty()) {
      auto no = card(24);
      no->addChild(text("No matching settings", 19, ColorRole::OnSurface, FontWeight::SemiBold));
      no->addChild(text(
          "Try a task or everyday term such as “monitor”, “tiling”, “tap” or “shortcut”.", 14,
          ColorRole::OnSurfaceVariant, FontWeight::Normal, 3
      ));
      no->addChild(button("Browse settings", "home", [this] { navigate({}); }, ButtonVariant::Outline));
      content.addChild(std::move(no));
      return;
    }
    auto list = card(5, 0);
    for (const auto& hit : hits) {
      const auto& p = page(hit.pageId);
      const Setting* s = hit.settingId.empty() ? nullptr : &setting(hit.settingId);
      auto line = row(11);
      line->setPadding(8, 10);
      line->addChild(icon(p.icon, 20));
      const auto caption = domain(p.domain).title + " / " + p.title + (s ? " / " + s->group : "");
      line->addChild(copyBlock(
          s ? s->title
              : hit.bindingQuery.empty() ? p.title
                                         : actionLabel(hit.bindingQuery),
          caption + (s && s->advanced ? " · Advanced" : ""), 14
      ));
      auto b = button(
          "Open", "arrow-up-right",
          [this, loc = Location{p.domain, p.id}, id = hit.settingId, query = hit.bindingQuery] {
            m_bindingFilter = query;
            m_bindingGroup = "All";
            navigate(loc, id);
          },
          ButtonVariant::Ghost, 32
      );
      line->addChild(std::move(b));
      list->addChild(std::move(line));
      if (&hit != &hits.back()) {
        divider(*list);
      }
    }
    content.addChild(std::move(list));
  }

  void SettingsWindow::detail(Flex& content) {
    const auto& p = page(m_location.page);
    addTitle(content, domain(p.domain).title, p.title, p.summary);
    // Contextual sibling navigation is a single compact control, not a persistent
    // expanded category tree. The hub remains accessible via the breadcrumb.
    if (p.id == "layout") {
      addLayoutPicker(content);
    }
    if (p.id == "appearance" || p.id == "wallpaper") {
      addPreview(content, p.id);
    }
    if (p.id == "displays") {
      addDisplayMap(content);
    }
    if (p.id == "workspaces") {
      auto panel = card(14, 10);
      auto scope = row(12);
      scope->addChild(copyBlock("Monitor", "Workspace arrangements are configured per output.", 15));
      auto select = std::make_unique<Select>();
      select->setOptions({"DP-1 · External monitor", "eDP-1 · Built-in display"});
      select->setSize(280, 38);
      select->setSelectedIndexSilently(m_model.workspaceOutput());
      select->setOnSelectionChanged([this](std::size_t i, std::string_view) {
        m_model.selectWorkspaceOutput(i);
        requestBody(true);
      });
      scope->addChild(std::move(select));
      panel->addChild(std::move(scope));
      content.addChild(std::move(panel));
    }
    if (p.id == "rules") {
      addRules(content);
    }
    if (p.id == "desktop-widgets") {
      addDesktopWidgetEditor(content);
    }
    if (p.id == "apps") {
      auto hint = card(12, 6);
      auto r = row(10);
      r->addChild(icon("apps", 23));
      r->addChild(copyBlock(
          "Choose applications",
          "Defaults are based on the kind of link or file you open. The chooser only shows sample installed "
          "applications that support that type.",
          15
      ));
      hint->addChild(std::move(r));
      content.addChild(std::move(hint));
    }
    if (p.id == "shortcuts") {
      addBindings(content);
      addRelated(content, p);
      return;
    }
    if (p.id == "panels" || p.id == "dock") {
      addSurfaceManagement(content, p.id == "dock");
      if (m_surfaceGroups[p.id] != "Widget sections") {
        addPreview(content, "panels");
      }
      addSurfaceGroups(content, p);
      addRelated(content, p);
      return;
    }
    std::vector<std::string> groups;
    for (const auto& s : settings()) {
      if (s.page == p.id && s.id != "layout.mode" && (!s.advanced || m_showAdvanced)) {
        if (!std::ranges::contains(groups, s.group)) {
          groups.push_back(s.group);
        }
      }
    }
    for (const auto& group : groups) {
      std::vector<const Setting*> list;
      for (const auto& s : settings()) {
        if (s.page == p.id && s.id != "layout.mode" && s.group == group && (!s.advanced || m_showAdvanced)) {
          list.push_back(&s);
        }
      }
      addSection(content, list, group);
    }
    addRelated(content, p);
  }
  void
  SettingsWindow::addSection(Flex& content, const std::vector<const Setting*>& definitions, std::string_view title) {
    std::vector<const Setting*> visible;
    for (const auto* s : definitions) {
      if ((s->page == "panels" || s->page == "dock" || (s->page == "workspaces" && s->id.starts_with("output.")))
          && s->id != m_highlight
          && !controlEnabled(*s)) {
        continue;
      }
      visible.push_back(s);
    }
    if (visible.empty()) {
      return;
    }
    auto section = column(9);
    section->addChild(text(title, 16, ColorRole::OnSurface, FontWeight::SemiBold));
    auto rows = card(5, 0);
    for (const auto* s : visible) {
      rows->addChild(settingRow(*s));
      if (s != visible.back()) {
        divider(*rows);
      }
    }
    section->addChild(std::move(rows));
    content.addChild(std::move(section));
  }
  std::unique_ptr<Node> SettingsWindow::settingRow(const Setting& s) {
    if (s.control == Control::List) {
      auto block = column(10);
      block->setPadding(12);
      block->addChild(copyBlock(s.title, s.description, 14));
      if (controlEnabled(s)) {
        addListEditor(*block, s);
      } else {
        block->addChild(text("Not used in the current setup", 13, ColorRole::OnSurfaceVariant));
      }
      if (m_highlight == s.id) {
        m_highlightNode = block.get();
      }
      return block;
    }
    auto line = m_contentWidth < 650 ? column(10) : row(16);
    line->setPadding(12, 12);
    line->setMinHeight(64);
    auto copy = copyBlock(s.title, s.description, 14);
    if (m_contentWidth < 650) {
      copy->setFlexGrow(0);
    }
    if ((s.page == "panels" || s.page == "dock") && !m_model.monitorScope(s.page == "dock").empty()) {
      auto status = row(6);
      status->addChild(icon(m_model.inherited(s) ? "link" : "edit", 13, ColorRole::OnSurfaceVariant));
      status->addChild(text(m_model.inherited(s) ? "Inherited" : "Overridden", 12, ColorRole::OnSurfaceVariant));
      if (!m_model.inherited(s)) {
        status->addChild(button(
            "Inherit", "refresh",
            [this, &s] {
              m_model.resetInherited(s);
              requestBody(true);
            },
            ButtonVariant::Ghost, 24
        ));
      }
      copy->addChild(std::move(status));
    }
    line->addChild(std::move(copy));
    if (m_highlight == s.id) {
      line->setFill(colorSpecFromRole(ColorRole::PrimaryContainer, .7F));
      line->setBorder(colorSpecFromRole(ColorRole::Primary, .75F), 1);
      line->setRadius(9);
      m_highlightNode = line.get();
    }
    auto widget = control(s);
    if (m_contentWidth < 650) {
      auto controls = row(8);
      controls->setJustify(FlexJustify::End);
      controls->addChild(std::move(widget));
      line->addChild(std::move(controls));
    } else {
      line->addChild(std::move(widget));
    }
    return line;
  }

  bool SettingsWindow::controlEnabled(const Setting& s) const {
    if (s.page == "displays" && m_model.displayPreviewing()) {
      return false;
    }
    if (s.page == "displays" && s.id != "output.enabled" && !enabled(m_model, "output.enabled")) {
      return false;
    }
    if (s.id == "bar.auto_hide_delay_ms") {
      return selected(m_model, "bar.auto_hide_mode") == "When pointer leaves";
    }
    if (s.id == "bar.show_on_workspace_switch" || s.id == "bar.auto_hide_reserve_space") {
      return selected(m_model, "bar.auto_hide_mode") != "Never";
    }
    if (s.id == "dock.auto_hide_reveal_delay_ms") {
      return selected(m_model, "dock.auto_hide_mode") != "Never";
    }
    if (s.id.starts_with("bar.capsule_")) {
      return enabled(m_model, "bar.capsule");
    }
    if (s.id == "dock.magnification_scale") {
      return enabled(m_model, "dock.magnification");
    }
    if (s.id.starts_with("dock.launcher_") && s.id != "dock.launcher_position") {
      return selected(m_model, "dock.launcher_position") != "None";
    }
    if (s.id == "output.workspaces.names") {
      return selected(m_model, "output.workspaces") == "Named";
    }
    if (s.id == "output.min_workspaces") {
      return selected(m_model, "output.workspaces") == "Dynamic";
    }
    if (s.id == "output.workspaces.count") {
      return selected(m_model, "output.workspaces") == "Fixed count";
    }
    if (s.id == "wallpaper.automation.interval_seconds" || s.id == "wallpaper.automation.order") {
      return enabled(m_model, "wallpaper.automation.enabled");
    }
    if (s.id == "dock.position"
        || s.id == "dock.icon_size"
        || s.id == "dock.auto_hide_mode"
        || s.id == "dock.magnification") {
      return enabled(m_model, "dock.enabled");
    }
    if (s.id == "input.focus.hover_raises") {
      return selected(m_model, "input.focus.follows_mouse") != "Off";
    }
    if (s.id == "input.focus.hover_raise_delay_ms") {
      return enabled(m_model, "input.focus.hover_raises") && selected(m_model, "input.focus.follows_mouse") != "Off";
    }
    if (s.id == "idle.behavior.lock.timeout") {
      return enabled(m_model, "idle.behavior.lock.enabled");
    }
    if (s.id == "idle.behavior.screen-off.timeout") {
      return enabled(m_model, "idle.behavior.screen-off.enabled");
    }
    if (s.id == "shell.clipboard_history_max_entries" || s.id == "shell.clipboard_keep_from_closed_apps") {
      return enabled(m_model, "shell.clipboard_enabled");
    }
    if (s.id == "nightlight.temperature_night" || s.id == "nightlight.temperature_day" || s.id == "nightlight.force") {
      return enabled(m_model, "nightlight.enabled");
    }
    if (s.id == "network.active") {
      return enabled(m_model, "network.wifi");
    }
    return true;
  }

  std::unique_ptr<Node> SettingsWindow::control(const Setting& s) {
    const Value& value = m_model.get(s);
    const bool active = controlEnabled(s);
    const auto width = std::clamp(m_contentWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
      return column(0);
    case Control::Toggle: {
      auto t = std::make_unique<Toggle>();
      t->setCheckedImmediate(std::get<bool>(value));
      t->setEnabled(active);
      t->setTabFocusKey(s.id);
      auto* ptr = t.get();
      t->setOnChange([this, &s, ptr](bool v) {
        if (!m_model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_model.get(s)));
          feedback("Keep at least one display enabled.");
          return;
        }
        feedback("Preview updated · " + s.title);
        m_previewDirty = true;
        // Dependent controls need their enabled states recomputed.
        if (s.page == "panels"
            || s.page == "dock"
            || s.id == "output.enabled"
            || s.id == "wallpaper.automation.enabled"
            || s.id == "input.focus.hover_raises"
            || s.id == "idle.behavior.lock.enabled"
            || s.id == "idle.behavior.screen-off.enabled"
            || s.id == "nightlight.enabled"
            || s.id == "network.wifi"
            || s.id == "shell.clipboard_enabled") {
          requestBody(true);
        } else {
          m_surface.requestLayout();
        }
      });
      return t;
    }
    case Control::Choice: {
      const auto it = std::ranges::find(s.choices, std::get<std::string>(value));
      const auto index = static_cast<std::size_t>(std::distance(s.choices.begin(), it));
      auto c = std::make_unique<Select>();
      c->setOptions(s.choices);
      c->setSelectedIndexSilently(index);
      c->setEnabled(active);
      c->setSize(width, 38);
      c->setControlHeight(38);
      c->setFontSize(13);
      c->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) { change(s, s.choices.at(i)); });
      return c;
    }
    case Control::Stepper: {
      auto stepper = std::make_unique<Stepper>();
      stepper->setRange(s.minimum, s.maximum);
      stepper->setStep(s.step);
      stepper->setValue(std::get<int>(value));
      stepper->setValueSuffix(s.unit);
      stepper->setEnabled(active);
      stepper->setSize(std::min(186.F, width), 38);
      stepper->setOnValueChanged([this, &s](int n) {
        m_model.set(s, n);
        m_previewDirty = true;
        feedback("Preview updated · " + s.title);
      });
      stepper->setOnValueCommitted([this, &s](int) {
        if (s.page == "panels" || s.page == "dock") {
          requestBody(true);
        }
      });
      return stepper;
    }
    case Control::Length: {
      auto controls = row(7);
      const auto spec = std::get<std::string>(value);
      const bool percent = spec.ends_with('%');
      int n = std::stoi(spec);
      auto stepper = std::make_unique<Stepper>();
      stepper->setRange(0, percent ? 49 : s.maximum);
      stepper->setStep(1);
      stepper->setValue(n);
      stepper->setSize(160, 38);
      stepper->setEnabled(active);
      stepper->setOnValueChanged([this, &s, percent](int v) {
        m_model.set(s, std::to_string(v) + (percent ? "%" : "px"));
        m_previewDirty = true;
        feedback("Preview updated · " + s.title);
      });
      stepper->setOnValueCommitted([this](int) { requestBody(true); });
      controls->addChild(std::move(stepper));
      auto unit = std::make_unique<Select>();
      unit->setOptions({"px", "%"});
      unit->setSelectedIndexSilently(percent ? 1 : 0);
      unit->setSize(82, 38);
      unit->setEnabled(active);
      unit->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) {
        const int v = std::stoi(std::get<std::string>(m_model.get(s)));
        m_model.set(s, std::to_string(std::min(v, i ? 49 : s.maximum)) + (i ? "%" : "px"));
        requestBody(true);
      });
      controls->addChild(std::move(unit));
      return controls;
    }
    case Control::OptionalStepper: {
      auto controls = row(7);
      const auto n = std::get<std::optional<int>>(value);
      auto mode = std::make_unique<Select>();
      mode->setOptions({"Automatic", "Custom"});
      mode->setSelectedIndexSilently(n ? 1 : 0);
      mode->setSize(132, 38);
      mode->setEnabled(active);
      mode->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) {
        m_model.set(s, i ? std::optional<int>(12) : std::optional<int>{});
        requestBody(true);
      });
      controls->addChild(std::move(mode));
      if (n) {
        auto stepper = std::make_unique<Stepper>();
        stepper->setRange(s.minimum, s.maximum);
        stepper->setValue(*n);
        stepper->setStep(1);
        stepper->setValueSuffix("px");
        stepper->setSize(148, 38);
        stepper->setOnValueChanged([this, &s](int v) {
          m_model.set(s, std::optional<int>{v});
          m_previewDirty = true;
          feedback("Preview updated · " + s.title);
        });
        controls->addChild(std::move(stepper));
      }
      return controls;
    }
    case Control::Range: {
      auto container = row(8);
      auto slider = std::make_unique<Slider>();
      slider->setSize(width - 64, 38);
      slider->setRange(s.minimum, s.maximum);
      slider->setStep(s.step);
      slider->setValue(std::get<int>(value));
      slider->setEnabled(active);
      slider->setWheelAdjustEnabled(false);
      if ((s.page == "panels" || s.page == "dock") && !m_model.monitorScope(s.page == "dock").empty()) {
        slider->setOnDragEnd([this] { requestBody(true); });
      }
      auto shown = text(valueLabel(s, std::get<int>(value)), 13, ColorRole::OnSurfaceVariant);
      shown->setMinWidth(78);
      auto* label = shown.get();
      slider->setOnValueChanged([this, &s, label](double v) {
        const auto n = static_cast<int>(std::lround(v));
        if (m_model.set(s, n)) {
          label->setText(valueLabel(s, n));
          feedback("Preview updated · " + s.title);
          m_previewDirty = true;
          m_surface.requestLayout();
        }
      });
      container->addChild(std::move(slider));
      container->addChild(std::move(shown));
      return container;
    }
    case Control::Color: {
      const auto& current = std::get<std::string>(value);
      auto controls = column(7);
      controls->setSize(width, 0);
      std::vector<std::string> labels{"Default / inherit"}, tokens{""};
      std::vector<ColorSpec> indicators{clearColorSpec()};
      for (const auto& role : kColorRoleTokens) {
        std::string name(role.token);
        std::ranges::replace(name, '_', ' ');
        if (!name.empty()) {
          name.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(name.front())));
        }
        labels.push_back(name);
        tokens.emplace_back(role.token);
        indicators.push_back(colorSpecFromRole(role.role));
      }
      const bool custom = current.starts_with('#');
      labels.push_back(custom ? current : "Custom color…");
      tokens.emplace_back("custom");
      Color customColor = palette.primary;
      if (custom) {
        try {
          customColor = hex(current);
        } catch (const std::invalid_argument&) {
        }
      }
      indicators.push_back(fixedColorSpec(customColor));
      auto select = std::make_unique<Select>();
      select->setOptions(labels);
      select->setOptionIndicators(indicators);
      select->setSize(width, 38);
      select->setEnabled(active);
      auto it = std::ranges::find(tokens, current);
      select->setSelectedIndexSilently(
          custom                   ? labels.size() - 1
              : it == tokens.end() ? 0
                                   : static_cast<std::size_t>(std::distance(tokens.begin(), it))
      );
      select->setOnSelectionChanged([this, &s, tokens](std::size_t i, std::string_view) {
        const auto& token = tokens.at(i);
        m_model.set(s, token == "custom" ? std::string("#fd9900") : token);
        requestBody(true);
      });
      controls->addChild(std::move(select));
      if (custom) {
        auto input = std::make_unique<Input>();
        input->setSize(width, 38);
        input->setValue(current);
        input->setPlaceholder("#RRGGBB");
        auto* ptr = input.get();
        input->setOnChange([this, &s, ptr](const std::string& v) {
          try {
            (void)hex(v);
            ptr->setInvalid(false);
            m_model.set(s, v);
            m_previewDirty = true;
            m_surface.requestLayout();
          } catch (const std::invalid_argument&) {
            ptr->setInvalid(true);
          }
        });
        controls->addChild(std::move(input));
      }
      return controls;
    }
    case Control::Text: {
      auto input = std::make_unique<Input>();
      input->setValue(std::get<std::string>(value));
      input->setSize(width, 38);
      input->setFontSize(13);
      input->setEnabled(active);
      input->inputArea()->setTabFocusKey(s.id);
      input->setOnChange([this, &s](const std::string& v) {
        m_model.set(s, v);
        feedback("Preview updated · " + s.title);
      });
      return input;
    }
    case Control::Application: {
      const auto& app = application(std::get<std::string>(value));
      auto b = row(8);
      b->setSize(width, 0);
      b->addChild(icon(app.icon, 22, ColorRole::OnSurfaceVariant));
      auto name = text(app.name, 14, ColorRole::OnSurface, FontWeight::Medium, 0);
      name->setFlexGrow(1);
      b->addChild(std::move(name));
      b->addChild(button("Change", "chevron-right", [this, &s] { beginAppPicker(s); }, ButtonVariant::Outline, 36));
      return b;
    }
    }
    return {};
  }

  void SettingsWindow::change(const Setting& s, Value value) {
    if (!m_model.set(s, std::move(value))) {
      feedback("That value is not available in this preview.");
      return;
    }
    feedback("Preview updated · " + s.title);
    if (s.id == "theme.mode") {
      synchronizeTheme();
      m_chromeDirty = true;
      requestBody(true);
    } else if (
        s.page == "panels"
        || s.page == "dock"
        || s.page == "displays"
        || s.id == "layout.mode"
        || s.id == "output.workspaces"
        || s.id == "input.focus.follows_mouse"
    ) {
      requestBody(true);
    } else {
      m_previewDirty = true;
      m_surface.requestLayout();
    }
  }
  void SettingsWindow::synchronizeTheme() {
    const auto light = selected(m_model, "theme.mode") == "Light";
    m_theme(light);
    m_chromeDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::addLayoutPicker(Flex& content) {
    auto section = column(9);
    section->addChild(text("Window arrangement", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    section->addChild(text(
        "Choose the default way windows are placed in a workspace.", 13, ColorRole::OnSurfaceVariant,
        FontWeight::Normal, 0
    ));
    const auto& def = setting("layout.mode");
    const auto current = selected(m_model, def.id);
    const std::array<std::string_view, 4> descriptions{
        "A horizontal strip of columns", "Recursive split tiling", "Main window with a stack",
        "Overlapping floating windows"
    };
    const std::size_t cols = m_contentWidth >= 760 ? 4 : 2;
    const float tileW = (m_contentWidth - static_cast<float>(cols - 1) * 10 - 6) / static_cast<float>(cols);
    for (std::size_t start = 0; start < def.choices.size(); start += cols) {
      auto band = row(10);
      for (std::size_t i = start; i < std::min(start + cols, def.choices.size()); ++i) {
        const auto& mode = def.choices[i];
        const bool active = mode == current;
        auto tile = box(active ? palette.primaryContainer : palette.surfaceContainerLow, tileW, 170, 12);
        auto slot = box(clearColor(), tileW - 20, 89, 8);
        Model example = m_model;
        example.set(def, mode);
        slot->addChild(desktopPreview(example, "layout", slot->width(), slot->height()));
        m_layoutPreviews.emplace_back(slot.get(), mode);
        place(*tile, std::move(slot), 10, 10);
        place(*tile, text(mode, 15, active ? ColorRole::Primary : ColorRole::OnSurface, FontWeight::SemiBold), 11, 108);
        if (active) {
          place(*tile, icon("circle-check-filled", 18), tileW - 28, 108);
        }
        auto desc = text(descriptions[i], 12, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        desc->setMaxWidth(tileW - 22);
        place(*tile, std::move(desc), 11, 134);
        actionOverlay(*tile, [this, mode] { change(setting("layout.mode"), mode); }, active);
        band->addChild(std::move(tile));
      }
      section->addChild(std::move(band));
    }
    if (m_highlight == def.id) {
      m_highlightNode = section.get();
    }
    content.addChild(std::move(section));
  }

  void SettingsWindow::beginAppPicker(const Setting& s) {
    m_appPicker = s.id;
    m_appCandidate = selected(m_model, s.id);
    m_highlight.clear();
    m_message.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::cancelAppPicker() {
    const auto id = m_appPicker;
    m_appPicker.clear();
    m_appCandidate.clear();
    m_highlight = id;
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::appPicker(Flex& content) {
    const auto& s = setting(m_appPicker);
    addTitle(content, "DEFAULT APPS", "Choose an application", s.title + " · " + s.description);
    auto current = card(14, 9);
    auto r = row(12);
    const auto& old = application(selected(m_model, s.id));
    r->addChild(icon(old.icon, 25));
    r->addChild(copyBlock("Current default", old.name, 15));
    current->addChild(std::move(r));
    content.addChild(std::move(current));
    auto heading = row(8);
    heading->addChild(text("Compatible installed applications", 16, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    spacer(*heading);
    heading->addChild(text(std::to_string(s.choices.size()), 13, ColorRole::OnSurfaceVariant));
    content.addChild(std::move(heading));
    for (const auto& id : s.choices) {
      const auto& app = application(id);
      const float w = m_contentWidth - 2;
      auto tile = box(palette.surfaceContainerLow, w, 76, 12);
      auto mark = box(withAlpha(palette.primary, .11F), 42, 42, 10);
      place(*mark, icon(app.icon, 24), 9, 9);
      place(*tile, std::move(mark), 14, 17);
      auto name = text(app.name, 16, ColorRole::OnSurface, FontWeight::SemiBold, 0);
      name->setMaxWidth(w - 124);
      place(*tile, std::move(name), 70, 12);
      auto desc = text(
          app.description + (id == old.id ? " · Current default" : ""), 13, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      );
      desc->setMaxWidth(w - 124);
      place(*tile, std::move(desc), 70, 39);
      const bool selected = id == m_appCandidate;
      place(
          *tile,
          icon(
              selected ? "circle-check-filled" : "circle", 22,
              selected ? ColorRole::Primary : ColorRole::OnSurfaceVariant
          ),
          w - 40, 27
      );
      actionOverlay(
          *tile,
          [this, id] {
            m_appCandidate = id;
            requestBody(true);
          },
          selected
      );
      content.addChild(std::move(tile));
    }
    auto actions = row(8);
    spacer(*actions);
    actions->addChild(button("Cancel", "x", [this] { cancelAppPicker(); }, ButtonVariant::Outline, 40));
    auto confirm = button(
        "Set as default", "check",
        [this] {
          const auto id = m_appPicker;
          m_model.set(setting(id), m_appCandidate);
          const auto name = application(m_appCandidate).name;
          cancelAppPicker();
          feedback(name + " is the selected default in this preview.");
        },
        ButtonVariant::Primary, 40
    );
    confirm->setEnabled(m_appCandidate != old.id);
    actions->addChild(std::move(confirm));
    content.addChild(std::move(actions));
  }
  void SettingsWindow::addPreview(Flex& content, std::string_view kind) {
    auto previewCard = card(14, 10);
    auto r = row(16);
    auto slot =
        box(clearColor(), std::clamp(m_contentWidth * .42F, 180.F, kind == "panels" ? 280.F : 340.F),
            kind == "panels" ? 100.F : 145.F);
    m_preview = slot.get();
    m_previewKind = kind;
    updatePreview();
    r->addChild(std::move(slot));
    auto copy = column(7);
    copy->setFlexGrow(1);
    std::string title = "Desktop preview", desc = "See how your desktop changes as you adjust these options.";
    if (kind == "layout") {
      title = "Your windows, your way";
      desc = "Scrolling makes space horizontally. Dwindle splits recursively. Master keeps a primary app prominent. "
             "Stacking uses floating windows.";
    } else if (kind == "panels") {
      desc = "Position, size, visibility and spacing of the selected surface.";
    } else if (kind == "appearance") {
      desc =
          "The actual settings window uses the Pollen light or dark palette. Window decorations are illustrated here.";
    } else if (kind == "wallpaper") {
      desc = "Illustrated backgrounds let you try color and feel without changing the real wallpaper.";
    }
    copy->addChild(text(title, 16, ColorRole::OnSurface, FontWeight::SemiBold, 2));
    copy->addChild(text(desc, 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    if (kind == "appearance") {
      auto swatches = row(5);
      for (Color c :
           {palette.primary, palette.tertiary, palette.surface, palette.surfaceContainer, palette.onSurfaceVariant}) {
        auto swatch = box(c, 26, 22, 5);
        swatch->setBorder(palette.outlineVariant, 1);
        swatches->addChild(std::move(swatch));
      }
      copy->addChild(std::move(swatches));
    }
    r->addChild(std::move(copy));
    previewCard->addChild(std::move(r));
    content.addChild(std::move(previewCard));
  }
  void SettingsWindow::updatePreview() {
    if (m_preview) {
      empty(*m_preview);
      m_preview->addChild(desktopPreview(m_model, m_previewKind, m_preview->width(), m_preview->height()));
    }
    for (auto& [slot, mode] : m_layoutPreviews) {
      empty(*slot);
      Model example = m_model;
      example.set(setting("layout.mode"), mode);
      slot->addChild(desktopPreview(example, "layout", slot->width(), slot->height()));
    }
    m_previewDirty = false;
  }

  void SettingsWindow::addDisplayMap(Flex& content) {
    auto map = card(16, 12);
    auto header = row(8);
    header->addChild(text("Display arrangement", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    spacer(*header);
    auto swap = button(
        "Swap positions", "arrows-exchange",
        [this] {
          if (m_model.swapDisplays()) {
            requestBody(true);
          }
        },
        ButtonVariant::Outline, 32
    );
    swap->setEnabled(!m_model.displayPreviewing());
    header->addChild(std::move(swap));
    map->addChild(std::move(header));
    auto monitors = row(16);
    monitors->setJustify(FlexJustify::Center);
    for (std::size_t slot = 0; slot < 2; ++slot) {
      const auto i = m_model.reversedDisplays() ? 1 - slot : slot;
      const bool active = i == m_model.selectedDisplay();
      auto monitor = column(8);
      const float width = i == 0 ? std::min(240.F, m_contentWidth * .45F) : std::min(190.F, m_contentWidth * .35F);
      monitor->setSize(width, 0);
      auto b = button(
          i == 0 ? "1  ·  DP-1" : "2  ·  eDP-1", "device-desktop",
          [this, i] {
            m_model.selectDisplay(i);
            requestBody(true);
          },
          active ? ButtonVariant::Primary : ButtonVariant::Outline, i == 0 ? 108 : 82
      );
      b->setGlyphSize(28);
      b->setSelected(active);
      monitor->addChild(std::move(b));
      monitor->addChild(text(i == 0 ? "External monitor" : "Built-in display", 13, ColorRole::OnSurfaceVariant));
      monitors->addChild(std::move(monitor));
    }
    map->addChild(std::move(monitors));
    map->addChild(text(
        std::format("Editing {}  ·  Select a screen above.", m_model.selectedDisplay() == 0 ? "DP-1" : "eDP-1"), 13,
        ColorRole::Primary, FontWeight::Medium
    ));
    map->addChild(text(
        "Changes are staged. Preview displays, then keep or revert within 15 seconds. No real output is changed.", 13,
        ColorRole::OnSurfaceVariant, FontWeight::Normal, 3
    ));
    content.addChild(std::move(map));
  }
  void SettingsWindow::previewDisplays() {
    if (!m_model.beginDisplayPreview()) {
      return;
    }
    m_seconds = 15;
    m_displayTimer.startRepeating(std::chrono::seconds(1), [this] {
      if (--m_seconds <= 0) {
        revertDisplays();
        feedback("Display preview timed out; previous layout restored.");
      } else if (m_countdown) {
        m_countdown->setText(std::format("Reverting in {} seconds.", m_seconds));
        m_surface.requestLayout();
      }
    });
    requestBody(true);
    m_actionsDirty = true;
  }
  void SettingsWindow::keepDisplays() {
    m_displayTimer.stop();
    m_model.keepDisplays();
    feedback("Display preview kept for this session.");
    requestBody(true);
  }
  void SettingsWindow::revertDisplays() {
    m_displayTimer.stop();
    m_model.revertDisplays();
    feedback("Previous display layout restored.");
    requestBody(true);
  }

  void SettingsWindow::addRules(Flex& content) {
    auto list = card(12, 9);
    auto head = row(9);
    head->addChild(text("Application rules", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    spacer(*head);
    head->addChild(button(
        "Add rule", "plus",
        [this] {
          m_model.rules.push_back({"org.example.App", "", "", true, false, false, 100});
          m_ruleIndex = m_model.rules.size() - 1;
          feedback("New sample rule added.");
          requestBody(true);
        },
        ButtonVariant::Primary, 34
    ));
    list->addChild(std::move(head));
    list->addChild(text(
        "Rules are evaluated in order. Later matching rules can override earlier ones.", 13,
        ColorRole::OnSurfaceVariant, FontWeight::Normal, 3
    ));
    for (std::size_t i = 0; i < m_model.rules.size(); ++i) {
      const auto& r = m_model.rules[i];
      auto line = row(7);
      auto b = button(
          r.appId.empty() ? r.title : r.appId, "list-details",
          [this, i] {
            m_ruleIndex = i;
            requestBody(true);
          },
          ButtonVariant::Ghost, 39
      );
      b->setSelected(i == m_ruleIndex);
      b->setFlexGrow(1);
      b->setContentAlign(ButtonContentAlign::Start);
      line->addChild(std::move(b));
      line->addChild(text(r.floating ? "Floating" : "Tiled", 12, ColorRole::OnSurfaceVariant));
      line->addChild(button(
          "", "trash",
          [this, i] {
            m_model.rules.erase(m_model.rules.begin() + static_cast<std::ptrdiff_t>(i));
            m_ruleIndex = std::min(m_ruleIndex, m_model.rules.empty() ? 0 : m_model.rules.size() - 1);
            feedback("Sample rule removed.");
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      ));
      list->addChild(std::move(line));
    }
    content.addChild(std::move(list));
    if (m_model.rules.empty()) {
      return;
    }
    m_ruleIndex = std::min(m_ruleIndex, m_model.rules.size() - 1);
    auto editor = card(15, 12);
    editor->addChild(text("Edit selected rule", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    editor->addChild(text(
        "Match an application ID or window title, then choose its behavior. Values are illustrative.", 13,
        ColorRole::OnSurfaceVariant, FontWeight::Normal, 3
    ));
    auto field = [this, &editor](std::string_view title, std::string Rule::* member) {
      auto line = row(12);
      line->addChild(text(title, 14));
      spacer(*line);
      auto input = std::make_unique<Input>();
      input->setSize(std::clamp(m_contentWidth * .53F, 190.F, 350.F), 38);
      input->setValue(m_model.rules[m_ruleIndex].*member);
      input->setOnChange([this, member](const std::string& value) {
        m_model.rules[m_ruleIndex].*member = value;
        feedback("Rule edited.");
      });
      line->addChild(std::move(input));
      editor->addChild(std::move(line));
    };
    field("Application ID", &Rule::appId);
    field("Window title", &Rule::title);
    field("Target workspace", &Rule::workspace);
    auto toggleRow = [this, &editor](std::string_view title, bool Rule::* member) {
      auto line = row(12);
      line->addChild(text(title, 14));
      spacer(*line);
      auto t = std::make_unique<Toggle>();
      t->setCheckedImmediate(m_model.rules[m_ruleIndex].*member);
      t->setOnChange([this, member](bool v) {
        m_model.rules[m_ruleIndex].*member = v;
        feedback("Rule edited.");
      });
      line->addChild(std::move(t));
      editor->addChild(std::move(line));
    };
    toggleRow("Open floating", &Rule::floating);
    toggleRow("Pin across workspaces", &Rule::pinned);
    toggleRow("Hide from screen capture", &Rule::captureBlocked);
    auto opacity = row(12);
    opacity->addChild(text("Opacity", 14));
    spacer(*opacity);
    auto s = std::make_unique<Slider>();
    s->setSize(185, 38);
    s->setRange(20, 100);
    s->setStep(5);
    s->setValue(m_model.rules[m_ruleIndex].opacity);
    s->setWheelAdjustEnabled(false);
    auto l = text(std::to_string(m_model.rules[m_ruleIndex].opacity) + "%", 13, ColorRole::OnSurfaceVariant);
    auto* ptr = l.get();
    s->setOnValueChanged([this, ptr](double v) {
      m_model.rules[m_ruleIndex].opacity = static_cast<int>(std::lround(v));
      ptr->setText(std::to_string(m_model.rules[m_ruleIndex].opacity) + "%");
      feedback("Rule edited.");
    });
    opacity->addChild(std::move(s));
    opacity->addChild(std::move(l));
    editor->addChild(std::move(opacity));
    content.addChild(std::move(editor));
  }
  void SettingsWindow::addRelated(Flex& content, const Page& p) {
    auto related = column(8);
    related->addChild(text("Related settings", 16, ColorRole::OnSurface, FontWeight::SemiBold));
    auto options = row(8);
    options->setWrap(true);
    for (const auto& id : p.related) {
      const auto& target = page(id);
      auto b = button(
          target.title, target.icon, [this, loc = Location{target.domain, target.id}] { navigate(loc); },
          ButtonVariant::Outline, 36
      );
      b->setFontSize(13);
      options->addChild(std::move(b));
    }
    related->addChild(std::move(options));
    content.addChild(std::move(related));
  }
} // namespace pollen
