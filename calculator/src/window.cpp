#include "window.h"

#include "core/input/key_symbols.h"
#include "core/text_clipboard.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace calc {
  namespace {
    using namespace std::chrono_literals;

    std::string message(const Problem& problem) {
      switch (problem.kind) {
      case Problem::Kind::Parentheses:
        return i18n::tr("calculator.parentheses");
      case Problem::Kind::Timeout:
        return i18n::tr("calculator.timeout");
      case Problem::Kind::TooLong:
        return i18n::tr("calculator.too-long");
      case Problem::Kind::Invalid:
        return problem.reason.empty() ? i18n::tr("calculator.invalid") : problem.reason;
      }
      return {};
    }

    bool operation(std::string_view key) { return key == "+" || key == "−" || key == "×" || key == "÷"; }

    std::string keypadValue(const KeyboardEvent& e, std::string_view decimal) {
      if (KeySymbol::isEscape(e.sym)) {
        return "AC";
      }
      if (e.modifiers & (KeyMod::Ctrl | KeyMod::Alt | KeyMod::Super)) {
        return {};
      }
      if (KeySymbol::isBackspace(e.sym)) {
        return "backspace";
      }
      if (e.sym == XKB_KEY_KP_Decimal || e.sym == XKB_KEY_KP_Separator || (e.utf32 == ',' && decimal == ",")) {
        return ".";
      }
      switch (e.utf32) {
      case '*':
        return "×";
      case '-':
        return "−";
      case '/':
        return "÷";
      default:
        if (e.utf32 < 128 && std::string_view("0123456789.()+%=").contains(static_cast<char>(e.utf32))) {
          return std::string(1, static_cast<char>(e.utf32));
        }
        return {};
      }
    }
  } // namespace

  Window::Window(WaylandConnection& connection, RenderContext& render, TextInputService& textInput)
      : m_connection(connection), m_render(render), m_surface(connection),
        m_evaluator([this](Result answer) { evaluated(std::move(answer)); }), m_decimal(m_evaluator.decimalPoint()) {
    m_surface.setRenderContext(&render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setConfigureCallback([this](auto, auto) { refresh(); });
    m_surface.setScaleChangedCallback([this](auto) { refresh(); });
    m_surface.setPrepareFrameCallback([this](bool, bool layout) { prepare(layout); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) {
      m_connection.setCursorShape(serial, shape);
    });
    connection.setPointerEventCallback([this](const auto& event) { pointer(event); });
    connection.setKeyboardEventCallback([this](const auto& event) { keyboard(event); });
    connection.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
      if (!entered && surface == m_surface.wlSurface()) {
        m_dispatcher.cancelPointerCapture();
        for (auto& key : m_keys) {
          key.held.clear();
          key.release.stop();
          key.button->setPressedVisual(false);
        }
      }
    });
    if (!m_surface.initialize(
            nullptr,
            {.width = 376,
             .height = 522,
             .minWidth = 300,
             .minHeight = 434,
             .title = i18n::tr("calculator.title"),
             .appId = "dev.noctalia.Pollen.Calculator"}
        )) {
      throw std::runtime_error("Cannot open Calculator");
    }
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &textInput);
  }

  Window::~Window() {
    m_connection.setKeyboardEventCallback({});
    m_connection.setPointerEventCallback({});
    m_connection.setKeyboardFocusCallback({});
    m_dispatcher.setSceneRoot(nullptr);
    m_dispatcher.setTextInputContext(nullptr, nullptr);
    m_surface.setSceneRoot(nullptr);
  }

  void Window::pointer(const PointerEvent& event) {
    if (event.surface != m_surface.wlSurface()) {
      return;
    }
    const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_dispatcher.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      m_dispatcher.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_dispatcher.pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      m_dispatcher.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      if (event.pressed && m_input && m_dispatcher.focusedArea() == m_input->inputArea()) {
        resumeEditing();
      }
      break;
    case PointerEvent::Type::Axis:
      m_dispatcher.pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
          event.axisGestureSerial
      );
      break;
    }
  }

  void Window::highlightKey(const KeyboardEvent& e, std::string_view value) {
    const auto* focus = m_dispatcher.focusedArea();
    const bool activate = !e.modifiers && KeySymbol::isEnterOrSpace(e.sym);
    if (activate && focus == m_input->inputArea() && KeySymbol::isEnter(e.sym)) {
      value = "=";
    }
    for (auto& key : m_keys) {
      // Match releases by physical key even when Shift was released first.
      if (!e.pressed) {
        if (std::erase(key.held, e.key) && key.held.empty()) {
          // A quick tap can arrive in the same frame as its release.
          key.release.start(60ms, [button = key.button] { button->setPressedVisual(false); });
        }
        continue;
      }
      if (key.value == value || (activate && focus == key.button->inputArea())) {
        key.release.stop();
        key.held.push_back(e.key);
        key.button->setPressedVisual(true);
        return;
      }
    }
  }

  void Window::keyboard(const KeyboardEvent& e) {
    if (!m_input || m_connection.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (!e.pressed) {
      highlightKey(e, {});
    } else if (!e.preedit) {
      const auto value = keypadValue(e, m_decimal);
      if (!e.repeat) {
        highlightKey(e, value);
      }
      if (KeySymbol::isTab(e.sym)) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0);
        return;
      }
      if (value == "AC" || value == "=" || operation(value) || value == "%" || value == ".") {
        press(value);
        return;
      }
      if (KeySymbol::isLeft(e.sym)
          || KeySymbol::isRight(e.sym)
          || KeySymbol::isHome(e.sym)
          || KeySymbol::isEnd(e.sym)) {
        resumeEditing();
      }
      if (e.modifiers == KeyMod::Ctrl && (e.sym == XKB_KEY_c || e.sym == XKB_KEY_C)) {
        const auto state = m_input->textInputState();
        const bool outputSelected = m_output->focused() && !m_output->selectedText().empty();
        const bool inputSelected = m_input->inputArea()->focused() && state.cursor != state.anchor;
        if (!outputSelected && !inputSelected) {
          copy();
          return;
        }
      }
      if (m_dispatcher.focusedArea() == m_output && m_output->selectionKey(e.sym, e.modifiers)) {
        return;
      }
      if (!(e.modifiers & (KeyMod::Ctrl | KeyMod::Alt | KeyMod::Super))
          && e.utf32 >= 32
          && e.utf32 != 127
          && !KeySymbol::isSpace(e.sym)) {
        if (m_state == State::Accepted) {
          m_input->selectAll();
        }
        m_dispatcher.setFocus(m_input->inputArea());
      }
      if (KeySymbol::isBackspaceOrDelete(e.sym) || e.modifiers == KeyMod::Ctrl) {
        m_dispatcher.setFocus(m_input->inputArea());
      }
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
  }

  void Window::build() {
    m_root = ui::box({.fill = colorSpecFromRole(ColorRole::Surface)});
    m_root->setAnimationManager(&m_animations);
    auto heading = ui::row(
        {.out = &m_heading, .align = FlexAlign::Center, .gap = 8.F, .height = 48.F},
        ui::glyph({.glyph = "calculator", .glyphSize = 20.F, .color = colorSpecFromRole(ColorRole::Primary)}),
        ui::label(
            {.text = i18n::tr("calculator.title"),
             .font = {.size = Style::fontSizeTitle, .weight = FontWeight::SemiBold},
             .color = colorSpecFromRole(ColorRole::OnSurface)}
        )
    );
    heading->setPosition(14, 0);
    m_root->addChild(std::move(heading));
    m_root->addChild(ui::inputArea({.out = &m_drag, .onPress = [this](const auto& p) {
                                      if (p.pressed) {
                                        m_surface.beginMove(p.serial);
                                      }
                                    }}));
    auto controls = ui::row({.out = &m_controlsRow, .align = FlexAlign::Center});
    m_controls.appendTo(
        *controls, m_surface,
        {i18n::tr("calculator.minimize"), i18n::tr("calculator.maximize"), i18n::tr("calculator.close")}
    );
    m_root->addChild(std::move(controls));

    m_root->addChild(
        ui::box(
            {.out = &m_display,
             .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
             .border = colorSpecFromRole(ColorRole::OutlineVariant),
             .borderWidth = Style::borderWidth,
             .styleRadius = Style::radiusXl}
        )
    );
    m_display->addChild(
        ui::input(
            {.out = &m_input,
             .placeholder = i18n::tr("calculator.expression"),
             .font = TextFont{.size = 18.F},
             .horizontalPadding = 0.F,
             .clearButtonEnabled = false,
             .frameVisible = false,
             .textAlign = TextAlign::End,
             .onChange = [this](const auto& expression) { changed(expression); },
             .onSubmit = [this](const auto&) { submit(); },
             .submitOnFocusLoss = false}
        )
    );
    m_display->addChild(
        ui::selectableLabel(
            {.out = &m_output,
             .label = {
                 .text = m_text,
                 .font = {.size = 40.F, .weight = FontWeight::Medium, .features = "tnum"},
                 .color = colorSpecFromRole(ColorRole::OnSurface),
                 .maxLines = 1,
                 .textAlign = TextAlign::End
             }}
        )
    );
    m_display->addChild(
        ui::button(
            {.out = &m_copy,
             .glyph = "copy",
             .glyphSize = 17.F,
             .controlHeight = 34.F,
             .enabled = false,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("calculator.copy"),
             .padding = 0.F,
             .onClick = [this] { copy(); }}
        )
    );

    for (const std::string key : {"(", ")", "Ans", "backspace", "AC", "±", "%", "÷", "7", "8", "9", "×",
                                  "4", "5", "6",   "−",         "1",  "2", "3", "+", "0", ".", "="}) {
      const bool slim = m_keys.size() < 4;
      const bool op = operation(key);
      const bool action = key == "AC" || key == "±" || key == "%";
      const auto variant = slim ? ButtonVariant::Ghost : key == "=" ? ButtonVariant::Primary : ButtonVariant::Default;
      const float size = key == "Ans" || key == "AC" ? 16.F : slim ? 19.F : op || key == "=" ? 25.F : 21.F;
      auto button = ui::button(
          {.font = TextFont{.size = size, .weight = FontWeight::Medium, .features = "tnum"},
           .variant = variant,
           .padding = 0.F,
           .styleRadius = Style::radiusLg,
           .onClick = [this, key] { press(key); }}
      );
      if (key == "backspace") {
        button->setGlyph("backspace");
        button->setGlyphSize(22.F);
        button->setTooltip(i18n::tr("calculator.backspace"));
      } else {
        button->setText(key == "." ? m_decimal : key);
      }
      if (key == "Ans" || key == "AC" || key == "±") {
        button->setTooltip(
            i18n::tr(
                key == "Ans"      ? "calculator.answer"
                    : key == "AC" ? "calculator.clear"
                                  : "calculator.sign"
            )
        );
      }
      if (op) {
        button->setCustomPalette(
            Button::surfacePalette(colorSpecFromRole(ColorRole::PrimaryContainer), ColorRole::OnPrimaryContainer)
        );
      } else if (action) {
        button->setCustomPalette(
            Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::Primary)
        );
      }
      m_keys.push_back({.value = key, .button = button.get()});
      m_root->addChild(std::move(button));
    }
    m_surface.setSceneRoot(m_root.get());
    m_dispatcher.setSceneRoot(m_root.get());
    m_dispatcher.setFocus(m_input->inputArea());
  }

  void Window::prepare(bool layout) {
    if (!m_surface.width() || !m_surface.height() || !m_render.makeCurrent(m_surface.renderTarget())) {
      return;
    }
    auto& renderer = m_surface.renderTarget().renderer();
    if (!m_root) {
      build();
      layout = true;
    }
    m_controls.sync(m_surface);
    if (!layout && !m_root->layoutDirty()) {
      return;
    }
    const auto w = static_cast<float>(m_surface.width()), h = static_cast<float>(m_surface.height());
    m_root->setSize(w, h);
    constexpr float inset = 12.F, gap = 7.F;
    const bool header = m_surface.showsWindowControls();
    m_heading->setVisible(header);
    m_drag->setVisible(header);
    m_controlsRow->setVisible(header);
    const float displayY = header ? 48.F : inset;
    if (header) {
      m_drag->setSize(w, displayY);
      m_heading->layout(renderer);
      m_controlsRow->layout(renderer);
      m_controlsRow->setPosition(w - m_controlsRow->width() - 8.F, (displayY - m_controlsRow->height()) / 2.F);
    }
    const float displayH = std::clamp(std::round(h * 0.22F), 92.F, 150.F);
    const float inputH = std::round(displayH * 0.37F);
    const float resultY = inputH + 4.F, resultH = displayH - resultY - 6.F;
    const float resultW = w - 2 * inset - 68.F;
    m_display->setPosition(inset, displayY);
    m_display->setSize(w - 2 * inset, displayH);
    m_input->setControlHeight(inputH);
    m_input->arrange(renderer, {14, 6, w - 2 * inset - 28, inputH});
    m_copy->arrange(renderer, {8, resultY + (resultH - 34) / 2, 34, 34});
    auto font = m_output->label().font().sized(m_error ? 15.F : 40.F);
    // Font hinting rounds each digit separately. Recheck the fitted size before ellipsizing.
    while (font.size > 12.F) {
      const auto metrics = renderer.measureText(m_text, font);
      const auto fit =
          std::min((resultW - 2) / std::max(metrics.width, 1.F), resultH / std::max(metrics.bottom - metrics.top, 1.F));
      if (fit >= 1.F) {
        break;
      }
      font.size = std::max(12.F, std::min(font.size - 1, std::floor(font.size * fit)));
    }
    m_output->label().setFont(font);
    m_output->label().setMaxWidth(resultW);
    const auto size = m_output->measure(renderer, {});
    m_output->arrange(renderer, {52, resultY + (resultH - size.height) / 2.F, resultW, size.height});

    const float stepX = (w - 2 * inset + gap) / 4;
    const float slimY = displayY + displayH + 4;
    const float top = slimY + 44;
    const float stepY = (h - inset - top + gap) / 5;
    int cell = 0;
    for (auto& key : m_keys) {
      const int span = cell == 20 ? 2 : 1;
      const float left = inset + std::round(static_cast<float>(cell % 4) * stepX);
      const float right = inset + std::round(static_cast<float>(cell % 4 + span) * stepX) - gap;
      const float y = cell < 4 ? slimY : top + std::round(static_cast<float>(cell / 4 - 1) * stepY);
      const float bottom = cell < 4 ? slimY + 40 : top + std::round(static_cast<float>(cell / 4) * stepY) - gap;
      key.button->setControlHeight(bottom - y);
      key.button->arrange(renderer, {left, y, right - left, bottom - y});
      cell += span;
    }
    m_dispatcher.syncPointerHover();
  }

  void Window::insert(std::string text) {
    m_input->textInputApplyEdit({.commitText = std::move(text), .hasCommitText = true});
  }

  void Window::resumeEditing() {
    if (m_state == State::Accepted) {
      m_state = State::Editing;
      show(m_text);
    }
  }

  void Window::negate() {
    if (m_state == State::Accepted) {
      m_input->selectAll();
      insert("−Ans");
      return;
    }
    const auto state = m_input->textInputState();
    const auto& text = state.surroundingText;
    auto start = static_cast<std::size_t>(std::min(state.cursor, state.anchor));
    auto end = static_cast<std::size_t>(std::max(state.cursor, state.anchor));
    if (start == end) {
      constexpr std::string_view digits = "0123456789.,";
      if (start > 0 && text[start - 1] == '%') {
        --start;
      }
      if (std::string_view(text).substr(0, start).ends_with("Ans")) {
        start -= 3;
      } else if (start > 0 && text[start - 1] == ')') {
        int depth = 1;
        --start;
        while (start && depth > 0) {
          const char c = text[--start];
          depth += (c == ')') - (c == '(');
        }
      } else {
        while (start && digits.contains(text[start - 1])) {
          --start;
        }
        while (end < text.size() && digits.contains(text[end])) {
          ++end;
        }
      }
    }
    const auto prefix = std::string_view(text).substr(0, start);
    const std::string_view sign = prefix.ends_with('-') ? "-" : "−";
    if (prefix.ends_with(sign)) {
      const auto before = prefix.substr(0, start - sign.size());
      if (before.empty()
          || before.ends_with('(')
          || before.ends_with("×")
          || before.ends_with("÷")
          || before.ends_with('+')
          || before.ends_with("−")
          || before.ends_with('*')
          || before.ends_with('/')) {
        m_input->selectRange(start - sign.size(), end);
        insert(text.substr(start, end - start));
        return;
      }
    }
    m_input->selectRange(start, end);
    insert("−" + text.substr(start, end - start));
  }

  void Window::press(const std::string& key) {
    m_dispatcher.setFocus(m_input->inputArea());
    if (key == "=") {
      submit();
    } else if (key == "backspace") {
      m_dispatcher.keyEvent(XKB_KEY_BackSpace, 0, 0, true, false);
      m_dispatcher.keyEvent(XKB_KEY_BackSpace, 0, 0, false, false);
    } else if (key == "AC") {
      m_input->selectAll();
      insert("");
    } else if (key == "±") {
      negate();
    } else {
      const bool chain = operation(key) || key == "%";
      const bool accepted = m_state == State::Accepted;
      if (accepted) {
        m_input->selectAll();
      }
      insert((accepted && chain ? "Ans" : "") + (key == "." ? m_decimal : key));
    }
  }

  void Window::changed(const std::string& expression) {
    m_debounce.stop();
    m_evaluator.cancel();
    m_state = State::Editing;
    m_preview.reset();
    show(expression.empty() ? "0" : "");
    if (!expression.empty()) {
      m_debounce.start(75ms, [this] { m_evaluator.preview(m_input->value()); });
    }
  }

  void Window::submit() {
    if (m_input->value().empty() || m_state != State::Editing) {
      return;
    }
    if (!m_preview) {
      m_state = State::Submitting;
      if (m_debounce.active()) {
        m_debounce.stop();
        m_evaluator.preview(m_input->value());
      }
      show(i18n::tr("calculator.calculating"));
    } else if (*m_preview) {
      m_evaluator.accept();
      m_state = State::Accepted;
      showAnswer();
    } else {
      show(message(m_preview->error()), true);
    }
  }

  void Window::evaluated(Result result) {
    m_preview = std::move(result);
    if (m_state == State::Submitting) {
      m_state = State::Editing;
      submit();
    } else if (*m_preview) {
      showAnswer();
    }
  }

  void Window::showAnswer() {
    const auto& answer = m_preview->value();
    show(answer.approximate ? "≈ " + answer.text : answer.text);
  }

  void Window::show(std::string text, bool error) {
    m_text = std::move(text);
    m_error = error;
    m_output->setText(m_text);
    m_output->label().setColor(colorSpecFromRole(
        error                            ? ColorRole::Error
            : m_state == State::Accepted ? ColorRole::Primary
                                         : ColorRole::OnSurface
    ));
    m_copy->setEnabled(m_preview && m_preview->has_value());
    m_copied.stop();
    m_copy->setGlyph("copy");
    refresh();
  }

  void Window::copy() {
    if (auto* clipboard = Input::textClipboard(); clipboard && m_preview && *m_preview) {
      clipboard->setClipboardText(m_preview->value().text);
      m_copy->setGlyph("check");
      m_copied.start(1200ms, [this] { m_copy->setGlyph("copy"); });
    }
  }
} // namespace calc
