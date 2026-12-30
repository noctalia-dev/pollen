#include "window.h"

#include "core/input/key_chord.h"
#include "core/input/key_symbols.h"
#include "core/text_clipboard.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "scientific/input.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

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

    EditRange selection(const TextInputState& state) {
      return {
          static_cast<std::size_t>(std::min(state.cursor, state.anchor)),
          static_cast<std::size_t>(std::max(state.cursor, state.anchor))
      };
    }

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
      case U'×':
        return "×";
      case '-':
      case U'−':
        return "−";
      case '/':
      case U'÷':
      case U'∕':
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
        m_evaluator(
            [this](Result answer) { evaluated(std::move(answer)); },
            [this](Result result) { memoryChanged(std::move(result)); }
        ),
        m_decimal(m_evaluator.decimalPoint()) {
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
        m_ansPrefix = 0;
        m_dispatcher.cancelPointerCapture();
        m_keypad.release();
      }
    });
    if (!m_surface.initialize(
            nullptr,
            {.width = 376,
             .height = 562,
             .minWidth = 300,
             .minHeight = 474,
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
      m_ansPrefix = 0;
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

  void Window::keyboard(const KeyboardEvent& e) {
    if (!m_input || m_connection.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (!e.pressed) {
      m_keypad.highlight(e, {}, nullptr);
    } else if (!e.preedit) {
      auto value = keypadValue(e, m_decimal);
      const bool printable = isPlainPrintableKey(e.utf32, e.modifiers, e.preedit);
      if (scientific() && printable && (e.utf32 == '^' || e.utf32 == '!')) {
        value = static_cast<char>(e.utf32);
      }
      // Wait for the complete keyword so a stray letter never enters the expression.
      if (!scientific() && printable && value.empty() && !KeySymbol::isSpace(e.sym)) {
        if (m_ansPrefix != 2 || (e.utf32 != 's' && e.utf32 != 'S')) {
          const bool start = e.utf32 == 'a' || e.utf32 == 'A';
          const bool middle = m_ansPrefix == 1 && (e.utf32 == 'n' || e.utf32 == 'N');
          m_ansPrefix = start ? 1 : middle ? 2 : 0;
          return;
        }
        value = "Ans";
      }
      if (!KeySymbol::isModifier(e.sym)) {
        m_ansPrefix = 0;
      }
      if (KeySymbol::isEscape(e.sym) && !m_offer.empty()) {
        m_offer.clear();
        m_dispatcher.setFocus(m_input->inputArea());
        refresh();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && m_historyOpen) {
        toggleHistory();
        return;
      }
      if (!e.repeat) {
        const auto* focus = m_dispatcher.focusedArea();
        const bool submitKey = !e.modifiers && focus == m_input->inputArea() && KeySymbol::isEnter(e.sym);
        m_keypad.highlight(e, submitKey ? "=" : value, focus);
      }
      if (KeySymbol::isTab(e.sym)) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0);
        if (m_historyOpen) {
          m_history.reveal(m_dispatcher.focusedArea());
        }
        return;
      }
      if (value == "AC"
          || value == "="
          || value == "Ans"
          || isOperation(value)
          || value == "%"
          || value == "."
          || (scientific() && (value == "!" || value == ")"))) {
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
      if (printable && !KeySymbol::isSpace(e.sym)) {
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
        ui::segmented(
            {.out = &m_modes,
             .options = {{{i18n::tr("calculator.basic")}, {i18n::tr("calculator.scientific")}}},
             .fontSize = 13.F,
             .compact = true,
             .equalSegmentWidths = true,
             .onChange = [this](std::size_t) { switchMode(); }}
        )
    );
    m_root->addChild(
        ui::segmented(
            {.out = &m_angles,
             .options = {{{"Deg", {}, i18n::tr("calculator.degrees")}, {"Rad", {}, i18n::tr("calculator.radians")}}},
             .fontSize = 13.F,
             .compact = true,
             .equalSegmentWidths = true,
             .onChange = [this](std::size_t index) {
               m_angle = index == 0 ? Angle::Degrees : Angle::Radians;
               m_dispatcher.setFocus(m_input->inputArea());
               changed(m_input->value());
             }}
        )
    );
    m_root->addChild(
        ui::button(
            {.out = &m_openScientific,
             .text = i18n::tr("calculator.open-scientific"),
             .controlHeight = 32.F,
             .variant = ButtonVariant::Secondary,
             .onClick = [this] { openScientific(); }}
        )
    );
    m_root->addChild(
        ui::button(
            {.out = &m_dismiss,
             .glyph = "x",
             .glyphSize = 16.F,
             .controlHeight = 32.F,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("calculator.dismiss"),
             .padding = 0.F,
             .onClick = [this] {
               m_offer.clear();
               m_dispatcher.setFocus(m_input->inputArea());
               refresh();
             }}
        )
    );
    auto panel = m_history.build([this](const std::string& value) {
      if (!m_sideBySide) {
        toggleHistory();
      }
      m_dispatcher.setFocus(m_input->inputArea());
      m_input->selectAll();
      m_input->insertText(value);
    });
    m_panel = panel.get();
    m_root->addChild(std::move(panel));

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
        ui::label(
            {.out = &m_memoryLabel,
             .font = {.size = Style::fontSizeCaption, .weight = FontWeight::Medium},
             .color = colorSpecFromRole(ColorRole::Primary),
             .maxLines = 1,
             .ellipsize = TextEllipsize::End}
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
             .submitOnFocusLoss = false,
             .configure =
                 [this](Input& input) { input.setInsertFilter([this](auto text) { return acceptInsertion(text); }); }}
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

    m_root->addChild(
        ui::button(
            {.out = &m_historyButton,
             .glyph = "history",
             .glyphSize = 19.F,
             .controlHeight = 34.F,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("calculator.history"),
             .padding = 0.F,
             .onClick = [this] { toggleHistory(); }}
        )
    );
    auto memoryButton = [this](std::size_t index, const char* text, const char* tooltip, std::function<void()> action) {
      m_root->addChild(
          ui::button(
              {.out = &m_memoryKeys[index],
               .text = text,
               .font = TextFont{.size = 13.F, .weight = FontWeight::Medium},
               .controlHeight = 32.F,
               .variant = ButtonVariant::Ghost,
               .tooltip = i18n::tr(tooltip),
               .padding = 0.F,
               .onClick = std::move(action)}
          )
      );
    };
    memoryButton(0, "MC", "calculator.memory-clear", [this] { updateMemory(MemoryAction::Clear); });
    memoryButton(1, "MR", "calculator.memory-recall", [this] { recall(m_memory); });
    memoryButton(2, "M+", "calculator.memory-add", [this] { updateMemory(MemoryAction::Add); });
    memoryButton(3, "M−", "calculator.memory-subtract", [this] { updateMemory(MemoryAction::Subtract); });
    memoryButton(4, "MS", "calculator.memory-store", [this] { updateMemory(MemoryAction::Store); });

    m_keypad.build(*m_root, m_decimal, [this](const std::string& value) { press(value); });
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
    const auto width = static_cast<float>(m_surface.width()), h = static_cast<float>(m_surface.height());
    m_root->setSize(width, h);
    constexpr float inset = 12.F;
    const bool header = m_surface.showsWindowControls();
    m_sideBySide = m_historyOpen && width >= 620.F;
    const float w = m_sideBySide ? width - std::clamp(std::round(width * 0.4F), 272.F, 380.F) : width;
    m_heading->setVisible(header);
    m_drag->setVisible(header);
    m_controlsRow->setVisible(header);
    const float toolbarY = header ? 48.F : inset;
    const float displayY = toolbarY + 40.F;
    const float angleW = std::clamp(std::round(w * 0.32F), 96.F, 134.F);
    const float modeW = std::min(w - 2 * inset - (scientific() ? angleW + 8.F : 0.F), 224.F);
    m_modes->arrange(renderer, {inset, toolbarY, modeW, 32.F});
    m_angles->setVisible(scientific());
    m_angles->arrange(renderer, {w - inset - angleW, toolbarY, angleW, 32.F});
    float historyX = inset + 8;
    if (header) {
      m_drag->setSize(width, toolbarY);
      m_heading->layout(renderer);
      m_controlsRow->layout(renderer);
      m_controlsRow->setPosition(width - m_controlsRow->width() - 8.F, (toolbarY - m_controlsRow->height()) / 2.F);
      historyX = width - m_controlsRow->width() - 54.F;
    }
    const float displayH = std::clamp(std::round((h - 110.F) * 0.21F), 78.F, 150.F);
    const float inputH = std::round(displayH * 0.37F);
    const float resultY = inputH + 4.F, resultH = displayH - resultY - 6.F;
    const float resultW = w - 2 * inset - 68.F;
    m_display->setPosition(inset, displayY);
    m_display->setSize(w - 2 * inset, displayH);
    m_input->setControlHeight(inputH);
    m_historyButton->arrange(renderer, {historyX, header ? 7.F : displayY + 6 + (inputH - 34) / 2, 34, 34});
    float inputX = header ? 14.F : 52.F;
    if (!m_memory.empty()) {
      m_memoryLabel->setMaxWidth(w * 0.28F);
      const auto label = m_memoryLabel->Node::measure(renderer, {});
      m_memoryLabel->arrange(renderer, {inputX, 6 + (inputH - label.height) / 2, label.width, label.height});
      inputX += label.width + 10;
    }
    m_input->arrange(renderer, {inputX, 6, w - 2 * inset - inputX - 14, inputH});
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

    const float memoryY = displayY + displayH + 4;
    m_panel->setVisible(m_historyOpen);
    if (m_historyOpen) {
      m_history.sync();
      const float x = m_sideBySide ? w + 4 : inset;
      const float y = m_sideBySide ? toolbarY : memoryY;
      m_panel->arrange(renderer, {x, y, width - x - inset, h - y - inset});
    }
    const bool keypad = !m_historyOpen || m_sideBySide;
    const bool offer = keypad && !m_offer.empty();
    m_openScientific->setVisible(offer);
    m_dismiss->setVisible(offer);
    if (offer) {
      m_openScientific->arrange(renderer, {inset, memoryY, w - 2 * inset - 38.F, 32.F});
      m_dismiss->arrange(renderer, {w - inset - 32.F, memoryY, 32.F, 32.F});
    }
    const float memoryStep = (w - 2 * inset) / static_cast<float>(m_memoryKeys.size());
    for (std::size_t i = 0; i < m_memoryKeys.size(); ++i) {
      auto* button = m_memoryKeys[i];
      button->setVisible(keypad && !offer);
      button->setEnabled(!m_memoryBusy && (i < 2 ? !m_memory.empty() : m_preview && m_preview->has_value()));
      button->arrange(renderer, {inset + std::round(static_cast<float>(i) * memoryStep), memoryY, memoryStep, 32});
    }
    const float top = memoryY + 36;
    m_keypad.arrange(renderer, {inset, top, w - 2 * inset, h - top - inset}, keypad, scientific());
    m_dispatcher.syncPointerHover();
  }

  bool Window::scientific() const { return m_modes->selectedIndex() == 1; }

  bool Window::acceptInsertion(std::string_view text) {
    // Letters arrive individually while typing a function. Validate the full
    // expression before sending a preview to the worker.
    if (scientific() && text.size() == 1 && std::isalpha(static_cast<unsigned char>(text.front()))) {
      return true;
    }
    const auto type = inputType(text, m_decimal);
    if (type == InputType::Basic) {
      return true;
    }
    if (scientific()) {
      return type == InputType::Scientific;
    }
    m_offer.clear();
    if (type == InputType::Scientific && text.size() <= 4096) {
      if (m_historyOpen && !m_sideBySide) {
        toggleHistory();
      }
      m_offer = text;
    }
    refresh();
    return false;
  }

  void Window::switchMode() {
    m_ansPrefix = 0;
    m_dispatcher.setFocus(m_input->inputArea());
    auto draft = std::exchange(m_otherDraft, m_input->value());
    m_input->setValue(scientific() && draft.empty() ? m_otherDraft : draft);
    changed(m_input->value());
  }

  void Window::openScientific() {
    auto expression = std::move(m_offer);
    m_modes->setSelectedIndex(1);
    m_input->selectAll();
    m_input->insertText(expression);
  }

  void Window::toggleHistory() {
    m_offer.clear();
    m_historyOpen = !m_historyOpen;
    m_historyButton->setSelected(m_historyOpen);
    m_dispatcher.setFocus(m_input->inputArea());
    refresh();
  }

  void Window::updateMemory(MemoryAction action) {
    if (m_memoryBusy || (action != MemoryAction::Clear && !(m_preview && m_preview->has_value()))) {
      return;
    }
    m_dispatcher.setFocus(m_input->inputArea());
    m_memoryBusy = true;
    m_evaluator.updateMemory(action);
    refresh();
  }

  void Window::memoryChanged(Result result) {
    m_memoryBusy = false;
    if (result) {
      m_memory = std::move(result->recall);
      const auto& value = m_memory.size() < result->text.size() ? m_memory : result->text;
      m_memoryLabel->setText(m_memory.empty() ? "" : "M  " + value);
      m_memoryKeys[1]->setTooltip(m_memory.empty() ? i18n::tr("calculator.memory-recall") : result->text);
    } else {
      show(message(result.error()), true);
    }
    refresh();
  }

  void Window::recall(const std::string& value) {
    m_dispatcher.setFocus(m_input->inputArea());
    if (m_state == State::Accepted || m_input->value().empty()) {
      m_input->selectAll();
      m_input->insertText(value);
    } else {
      m_input->insertText("(" + value + ")");
    }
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
      m_input->insertText("−Ans");
      return;
    }
    const auto state = m_input->textInputState();
    const auto& text = state.surroundingText;
    const auto [start, end] = operandRange(text, selection(state));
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
          || before.ends_with('^')
          || before.ends_with('/')) {
        m_input->selectRange(start - sign.size(), end);
        m_input->insertText(text.substr(start, end - start));
        return;
      }
    }
    m_input->selectRange(start, end);
    m_input->insertText("−" + text.substr(start, end - start));
  }

  void Window::applyFunction(const std::string& key) {
    if (m_state == State::Accepted) {
      m_input->selectAll();
    }
    const auto state = m_input->textInputState();
    const auto& text = state.surroundingText;
    const auto [start, end] = operandRange(text, selection(state));
    const auto operand = m_state == State::Accepted ? "Ans" : text.substr(start, end - start);
    const bool suffix = key == "²" || key == "³" || key == "!";
    if (suffix && (operand.empty() || (key == "!" && operand.ends_with('!')))) {
      return;
    }
    m_input->selectRange(start, end);
    if (suffix) {
      m_input->insertText(postfix(operand, key, state.cursor != state.anchor && m_state != State::Accepted));
      return;
    }
    // A reciprocal acts as a single operand even on the right of a division.
    const bool reciprocal = key == "1÷(";
    const auto prefix = reciprocal ? "(" + key : key;
    m_input->insertText(prefix + operand + (reciprocal ? "))" : ")"));
    if (operand.empty()) {
      const auto caret = start + prefix.size();
      m_input->selectRange(caret, caret);
    }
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
      m_input->insertText("");
    } else if (key == "±") {
      negate();
    } else {
      if (key == ")" && scientific()) {
        const auto state = m_input->textInputState();
        const auto cursor = static_cast<std::size_t>(state.cursor);
        if (state.cursor == state.anchor
            && cursor < state.surroundingText.size()
            && state.surroundingText[cursor] == ')') {
          m_input->selectRange(cursor + 1, cursor + 1);
          return;
        }
      }
      if ((key.size() > 1 && key.ends_with('(')) || key == "²" || key == "³" || key == "!") {
        applyFunction(key);
        return;
      }
      const bool chain = isOperation(key) || key == "%";
      const bool accepted = m_state == State::Accepted;
      if (accepted) {
        m_input->selectAll();
      } else if (chain || key == ".") {
        const auto state = m_input->textInputState();
        if (key == "^" && state.cursor != state.anchor) {
          const auto [start, end] = selection(state);
          m_input->insertText("(" + state.surroundingText.substr(start, end - start) + ")^");
          return;
        }
        const auto range = keypadRange(state.surroundingText, selection(state), key, m_decimal);
        if (!range) {
          return;
        }
        m_input->selectRange(range->start, range->end);
      }
      m_input->insertText((accepted && chain ? "Ans" : "") + (key == "." ? m_decimal : key));
    }
  }

  void Window::changed(const std::string& expression) {
    m_offer.clear();
    m_debounce.stop();
    m_evaluator.cancel();
    m_state = State::Editing;
    m_preview.reset();
    show(expression.empty() ? "0" : "");
    if (!expression.empty()) {
      if (scientific() && inputType(expression, m_decimal) == InputType::Invalid) {
        m_preview = std::unexpected(Problem{Problem::Kind::Invalid});
        return;
      }
      m_debounce.start(75ms, [this] { m_evaluator.preview(m_input->value(), m_angle); });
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
        m_evaluator.preview(m_input->value(), m_angle);
      }
      show(i18n::tr("calculator.calculating"));
    } else if (*m_preview) {
      m_evaluator.accept();
      const auto& expression = m_input->value();
      Entry entry{expression, m_preview->value()};
      if (scientific() && (expression.contains("sin") || expression.contains("cos") || expression.contains("tan"))) {
        entry.angle = m_angle;
      }
      m_history.record(std::move(entry));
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
