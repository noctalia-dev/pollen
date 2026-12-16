#include "settings_window.h"

#include "core/files/resource_paths.h"
#include "core/input/key_modifiers.h"
#include "decoration.h"
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "preview.h"
#include "render/core/texture_manager.h"
#include "render/render_context.h"
#include "shortcut_inhibit.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui_parts.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <algorithm>
#include <cairo.h>
#include <chrono>
#include <cstring>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  namespace {
    using namespace parts;
    constexpr float kRail = 228;
    constexpr float kHeader = 66;
    constexpr float kBodyPad = 26;

    void empty(Box& n) {
      while (n.children().size() > 1) {
        n.removeChild(n.children().back().get());
      }
    }
    std::unique_ptr<Button>
    navButton(std::string_view title, std::string_view glyph, bool active, std::function<void()> callback) {
      auto b = button(title, glyph, std::move(callback), ButtonVariant::Ghost, 40);
      b->setContentAlign(ButtonContentAlign::Start);
      b->setPadding(7, 11);
      b->setStyleRadius(7);
      b->setGlyphSize(18);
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

  } // namespace

  SettingsWindow::SettingsWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput,
      std::function<void(bool, std::string_view)> theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)), m_model(readProfile()),
        m_surface(wayland), m_dropdown(wayland, render) {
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

  bool SettingsWindow::open(std::uint32_t width, std::uint32_t height, Location initial) {
    m_location = std::move(initial);
    m_history = {m_location};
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
    if ((!m_pickerTarget.empty() || m_files) && e.pressed) {
      if (e.sym == XKB_KEY_Escape) {
        closePicker();
        return;
      }
      if (e.sym == XKB_KEY_Tab || e.sym == XKB_KEY_ISO_Left_Tab) {
        if (m_pickerOverlay) {
          m_dispatcher.cycleTabFocusInSubtree(m_pickerOverlay, (e.modifiers & KeyMod::Shift) != 0);
        }
        return;
      }
      if ((e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l) && m_pickerSearch) {
        m_dispatcher.setFocus(m_pickerSearch->inputArea());
        m_pickerSearch->selectAll();
        return;
      }
      if (m_files && (e.modifiers & KeyMod::Alt) && e.sym == XKB_KEY_Up) {
        browseTo(m_files->directory.parent_path());
        return;
      }
      m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
      return;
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
      buildPicker();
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
      m_activeGroups[loc.page] = setting(m_highlight).group;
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
    m_searchBatches = 1;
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
    m_pickerDirty = !m_pickerTarget.empty() || m_files.has_value();
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    const float rail = w < 900 ? 192 : kRail;
    m_root = box(palette.surface, w, h);
    m_widgetDrag.setOverlayRoot(m_root.get());
    m_root->setAnimationManager(&m_animations);
    m_root->setPopupContext(&m_dropdown);
    m_dropdown.setParent(
        m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
    );
    auto header = box(palette.surface, w, kHeader);
    place(*header, logo(m_surface.renderTarget().renderer()), 18, 16);
    place(*header, text("Settings", 21, ColorRole::OnSurface, FontWeight::SemiBold), 60, 19);
    auto arrows = row(4);
    auto prev = button("", "chevron-left", [this] { back(); });
    m_backButton = prev.get();
    auto next = button("", "chevron-right", [this] { forward(); });
    next->setEnabled(m_historyIndex + 1 < m_history.size());
    prev->setTooltip("Go back (Alt+Left)");
    next->setTooltip("Go forward (Alt+Right)");
    prev->setSize(36, 38);
    next->setSize(36, 38);
    arrows->addChild(std::move(prev));
    arrows->addChild(std::move(next));
    place(*header, std::move(arrows), rail + 10, 14);

    const float searchX = rail + 104;
    const float modeX = w - (m_serverDecorated ? 54 : 165);
    const float searchW = std::min(460.F, modeX - searchX - 18);
    auto searchFrame = box(palette.surfaceContainerLow, searchW, 40, 8);
    searchFrame->setBorder(withAlpha(palette.outlineVariant, .4F), 1);
    place(*searchFrame, icon("search", 17, ColorRole::OnSurfaceVariant), 12, 12);
    auto input = std::make_unique<Input>();
    input->setValue(m_query);
    input->setPlaceholder("Search settings");
    input->setFrameVisible(false);
    input->setClearButtonEnabled(true);
    input->setFontSize(14);
    input->setControlHeight(38);
    input->setSize(searchW - 42, 38);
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
    Box* shortcut = nullptr;
    if (searchW >= 315) {
      auto hint = box(clearColor(), 51, 22, 5);
      hint->setBorder(withAlpha(palette.outlineVariant, .48F), 1);
      place(*hint, text("Ctrl + F", 11, ColorRole::OnSurfaceVariant), 6, 4);
      hint->setHitTestVisible(false);
      hint->setVisible(m_query.empty());
      shortcut = place(*searchFrame, std::move(hint), searchW - 61, 9);
    }
    m_search->setOnChange([this, shortcut](const std::string& value) {
      if (shortcut) {
        shortcut->setVisible(value.empty());
      }
      changeQuery(value);
    });
    place(*header, std::move(searchFrame), searchX, 13);
    const bool light = isResolvedLightTheme();
    auto mode = button(
        "", light ? "moon" : "sun",
        [this, light] { change(setting("theme.mode"), std::string(light ? "Dark" : "Light")); }, ButtonVariant::Outline,
        36
    );
    mode->setTooltip(light ? "Use dark mode" : "Use light mode");
    place(*header, std::move(mode), modeX, 15);

    if (!m_serverDecorated) {
      auto minimize = button("", "minus", [this] { m_surface.minimize(); });
      auto maximize = button("", "square", [this] { m_surface.toggleMaximized(); });
      auto close = button("", "x", [this] { m_surface.close(); });
      minimize->setTooltip("Minimize");
      maximize->setTooltip("Maximize / restore");
      close->setTooltip("Close");
      for (auto* b : {minimize.get(), maximize.get(), close.get()}) {
        b->setControlHeight(32);
        b->setSize(32, 32);
      }
      place(*header, std::move(minimize), w - 116, 17);
      place(*header, std::move(maximize), w - 80, 17);
      place(*header, std::move(close), w - 44, 17);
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
    place(*m_root, dividerLine(w), 0, kHeader);

    auto railBox = box(palette.surface, rail, h - kHeader - 1);
    addAccount(*railBox, rail);
    auto nav = column(4);
    nav->setSize(rail - 24, 0);
    for (const auto& d : domains()) {
      auto b = navButton(d.title, d.icon, d.id == m_location.domain && m_location.page != "profile", [this, id = d.id] {
        navigate({id, {}});
      });
      if (rail < 200) {
        b->setFontSize(13);
      }
      nav->addChild(std::move(b));
    }
    place(*railBox, std::move(nav), 12, 15);

    place(*m_root, std::move(railBox), 0, kHeader + 1);
    place(*m_root, dividerLine(1, h - kHeader - 1), rail, kHeader + 1);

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
    m_profileName = nullptr;
    m_profileAvatar = nullptr;
    m_initialsAvatar = nullptr;
    m_highlightNode = nullptr;
    m_layoutPreviews.clear();
    m_resetButton = nullptr;
    m_countdown = nullptr;
    m_scroll = nullptr;
    empty(*m_body);
    float scrollTop = 22;
    if (!m_query.empty() || !m_location.page.empty()) {
      auto crumb = row(5);
      crumb->setSize(m_bodyWidth - 2 * kBodyPad, 0);
      if (!m_query.empty()) {
        crumb->addChild(icon("search", 16, ColorRole::OnSurfaceVariant));
        crumb->addChild(text("Search", 13, ColorRole::OnSurfaceVariant));
        spacer(*crumb);
        crumb->addChild(button("Clear search", "x", [this] { clearSearch(); }, ButtonVariant::Ghost, 30));
      } else {
        const auto& category = domain(m_location.domain);
        crumb->addChild(button(
            category.title, category.icon, [this] { navigate({m_location.domain, {}}); }, ButtonVariant::Ghost, 30
        ));
        crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
        if (!m_appPicker.empty()) {
          crumb->addChild(
              button("Default apps & files", "folder", [this] { cancelAppPicker(); }, ButtonVariant::Ghost, 30)
          );
          crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
          crumb->addChild(text("Choose app", 13, ColorRole::OnSurfaceVariant));
        } else {
          crumb->addChild(text(page(m_location.page).title, 13, ColorRole::Primary));
        }
      }
      place(*m_body, std::move(crumb), kBodyPad, 9);
      scrollTop = 52;
    }
    m_contentWidth = m_bodyWidth - 2 * kBodyPad - 10;
    if (m_model.displayDirty() || m_model.displayPreviewing()) {
      auto actions = column(0);
      actions->setSize(m_contentWidth, 0);
      addDisplayActions(*actions);
      place(*m_body, std::move(actions), kBodyPad, scrollTop - 6);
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
    m_backButton->setEnabled(
        m_historyIndex > 0 || !m_query.empty() || !m_appPicker.empty() || m_editBinding || !m_widgetEditor.empty()
    );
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
