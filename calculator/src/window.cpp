#include "window.h"

#include "core/input/key_chord.h"
#include "core/input/key_symbols.h"
#include "core/text_clipboard.h"
#include "expression/input.h"
#include "i18n/i18n.h"
#include "programmer/expression.h"
#include "render/render_context.h"
#include "text_fit.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace calc {
  using namespace std::chrono_literals;

  Window::Window(WaylandConnection& connection, RenderContext& render, TextInputService& textInput)
      : m_connection(connection), m_render(render), m_surface(connection),
        m_evaluator(
            [this](Result answer) { evaluated(std::move(answer)); },
            [this](Result result) {
              if (auto error = m_memory.complete(std::move(result))) {
                show(message(*error), true);
              }
              refresh();
            }
        ),
        m_editor(m_evaluator.decimalPoint()) {
    m_surface.setRenderContext(&render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setConfigureCallback([this](auto, auto) { refresh(); });
    m_surface.setScaleChangedCallback([this](auto) { refresh(); });
    m_surface.setPrepareFrameCallback([this](bool, bool layout) { prepare(layout); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) {
      m_connection.setCursorShape(serial, shape);
    });
    m_dispatcher.setHoverChangeCallback([this](auto*, auto*) {
      m_tooltip.hide();
      refresh();
    });
    connection.setPointerEventCallback([this](const auto& event) { pointer(event); });
    connection.setKeyboardEventCallback([this](const auto& event) { keyboard(event); });
    connection.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
      if (!entered && surface == m_surface.wlSurface()) {
        m_editor.resetPrefix();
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
    if (m_hintFromKeyboard) {
      m_hintFromKeyboard = false;
      m_tooltip.hide();
      refresh();
    }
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
      m_tooltip.hide();
      m_editor.resetPrefix();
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
      m_hintFromKeyboard = true;
      m_tooltip.hide();
      if (e.modifiers == KeyMod::Ctrl) {
        m_editor.resetPrefix();
        if (const auto mode = ModePicker::shortcut(e.sym)) {
          switchMode(*mode);
          m_dispatcher.setFocus(m_input->inputArea());
          return;
        }
        if (e.sym == XKB_KEY_h || e.sym == XKB_KEY_H) {
          if (!e.repeat) {
            toggleHistory();
          }
          return;
        }
      }
      const auto key = m_editor.keyValue(*m_input, e, m_programmer.format.base);
      if (!key) {
        return;
      }
      const auto& value = *key;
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
          || (programming() && !value.empty() && value != "backspace")
          || value == "%"
          || value == "."
          || (scientific() && (value == "!" || value == ")"))) {
        press(value);
        return;
      }
      if (m_input->inputArea()->focused()
          && (KeySymbol::isLeft(e.sym)
              || KeySymbol::isRight(e.sym)
              || KeySymbol::isHome(e.sym)
              || KeySymbol::isEnd(e.sym))) {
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
      if ((isPlainPrintableKey(e.utf32, e.modifiers, e.preedit) && !KeySymbol::isSpace(e.sym))
          || KeySymbol::isBackspaceOrDelete(e.sym)
          || e.modifiers == KeyMod::Ctrl
          || (e.modifiers == KeyMod::Shift && KeySymbol::isInsert(e.sym))) {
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
            {.out = &m_title,
             .text = i18n::tr("calculator.title"),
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
    m_modes.build(*m_root, [this](Mode mode) { switchMode(mode); });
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
               changed(m_input->value(), m_draftId);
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
      recall(value, true);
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
        ui::input(
            {.out = &m_input,
             .placeholder = i18n::tr("calculator.expression"),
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
             .tooltip = i18n::tr("calculator.copy") + "  Ctrl+C",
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
             .tooltip = i18n::tr("calculator.history") + "  Ctrl+H",
             .padding = 0.F,
             .onClick = [this] { toggleHistory(); }}
        )
    );
    m_memory.build(
        *m_root, *m_display,
        [this](MemoryAction action) {
          if (m_memory.begin(action, m_preview && m_preview->has_value())) {
            m_dispatcher.setFocus(m_input->inputArea());
            m_evaluator.updateMemory(action);
            refresh();
          }
        },
        [this](const std::string& value) { recall(value); }
    );
    m_programmer.build(*m_root, *m_display, [this](programmer::Format next) { changeFormat(next); });
    m_keypad.build(*m_root, m_editor.decimal, [this](const std::string& value) { press(value); });
    m_tooltip.build(*m_root);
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
    m_modes.arrange(renderer, m_editor.mode, {inset, toolbarY, w - 2 * inset, Style::controlHeightSm});
    float historyX = inset + 8;
    if (header) {
      m_drag->setSize(width, toolbarY);
      m_controlsRow->layout(renderer);
      m_controlsRow->setPosition(width - m_controlsRow->width() - 8.F, (toolbarY - m_controlsRow->height()) / 2.F);
      historyX = width - m_controlsRow->width() - 54.F;
      m_title->setFont(
          fitText(renderer, m_title->text(), m_title->font().sized(Style::fontSizeTitle), historyX - 46.F, 40.F)
      );
      m_heading->layout(renderer);
    }
    const float displayH = programming() ? std::clamp(std::round(h * 0.30F), 153.F, 202.F)
                                         : std::clamp(std::round((h - 110.F) * 0.21F), 78.F, 150.F);
    const float formatY = toolbarY + Style::controlHeightSm + Style::spaceSm;
    const float formatH = m_programmer.arrange(renderer, programming(), formatY, w - 2 * inset, displayH);
    const float displayY = formatY + (programming() ? formatH + Style::spaceSm : 0.F);
    const float inputH = programming() ? 34.F : std::round(displayH * 0.37F);
    const float resultY = inputH + 4.F, resultH = displayH - resultY - 6.F;
    const float resultW = w - 2 * inset - 68.F;
    m_display->setPosition(inset, displayY);
    m_display->setSize(w - 2 * inset, displayH);
    m_input->setControlHeight(inputH);
    m_historyButton->arrange(renderer, {historyX, header ? 7.F : displayY + 6 + (inputH - 34) / 2, 34, 34});
    float inputX = header ? 14.F : 52.F;
    const float inputRight = w - 2 * inset - 14.F;
    const auto hintText = i18n::tr("calculator.expression");
    inputX += m_memory.arrangeLabel(
        renderer, {inputX, 6, inputRight - inputX - (programming() ? 32.F : 0.F), inputH}, hintText, w * 0.28F
    );
    m_output->setVisible(!programming());
    if (programming()) {
      m_copy->arrange(renderer, {inputX - 6, 6, 34, 34});
      inputX += 32;
    }
    const float inputW = inputRight - inputX;
    // History and Copy can both occupy this row. Only fit the hint to the
    // remaining width. Typed expressions scroll at their normal size.
    const bool hint = m_input->value().empty() && !m_input->composing();
    m_input->setFont(fitText(renderer, hint ? hintText : "0", {.size = 18.F}, inputW - Style::spaceSm, inputH - 2.F));
    m_input->arrange(renderer, {inputX, 6, inputW, inputH});
    if (!programming()) {
      m_copy->arrange(renderer, {8, resultY + (resultH - 34) / 2, 34, 34});
      const auto font = m_output->label().font().sized(m_error ? 15.F : 40.F);
      // The minimum is in logical pixels, even with a larger desktop text size.
      const auto fitted = fitText(renderer, m_text, font, resultW - 2, resultH, 11.F / m_render.textScale());
      m_output->label().setFont(fitted);
      m_output->setTooltip(renderer.measureText(m_text, fitted).width > resultW ? m_text : "");
      m_output->label().setMaxWidth(resultW);
      const auto size = m_output->measure(renderer, {});
      m_output->arrange(renderer, {52, resultY + (resultH - size.height) / 2.F, resultW, size.height});
    }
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
    m_memory.arrange(
        renderer, {inset, memoryY, w - 2 * inset, 32}, keypad && !offer, m_preview && m_preview->has_value()
    );
    const float top = memoryY + 36;
    m_angles->setVisible(keypad && scientific());
    m_keypad.arrange(
        renderer, {inset, top, w - 2 * inset, h - top - inset}, keypad, scientific() ? m_angles : nullptr,
        programming() ? m_programmer.format.base : 0
    );
    m_dispatcher.syncPointerHover();
    const auto* area = m_hintFromKeyboard ? m_dispatcher.focusedArea() : m_dispatcher.hoveredArea();
    m_tooltip.sync(renderer, m_dispatcher.pointerCaptured() ? nullptr : m_modes.hintFor(area));
  }

  bool Window::scientific() const { return m_editor.mode == Mode::Scientific; }

  bool Window::programming() const { return m_editor.mode == Mode::Programmer; }

  std::string Window::draft() const {
    // After accepting a calculation, Ans refers to its result. Restore the
    // original operand before evaluating the draft again (calculator-programmer).
    if (programming() && m_state == State::Accepted && m_preview->value().usedAns) {
      return StringUtils::replaceAll(m_input->value(), "Ans", m_programmer.format.print(*m_preview->value().usedAns));
    }
    return m_input->value();
  }

  void Window::changeFormat(programmer::Format next) {
    m_dispatcher.setFocus(m_input->inputArea());
    const auto previous = m_programmer.format;
    if (previous == next) {
      return;
    }
    if (next.base != previous.base || next.isSigned != previous.isSigned) {
      auto converted = programmer::convert(next.base != previous.base ? m_input->value() : draft(), previous, next);
      if (converted) {
        m_input->setValue(*converted);
      } else if (next.base != previous.base) {
        show(message(converted.error()), true);
        return;
      }
    } else if (m_state == State::Accepted) {
      m_input->setValue(draft());
    }
    m_programmer.format = next;
    // A base change only reformats the result. Keep the accepted state for chaining.
    if (m_state == State::Accepted && previous.base != next.base) {
      auto& answer = m_preview->value();
      const auto word = programmer::decimal(answer.recall, next);
      if (word) {
        answer.text = next.print(*word);
        showAnswer();
        return;
      }
    }
    changed(m_input->value());
  }

  bool Window::acceptInsertion(std::string_view text) {
    if (text.empty() || text.size() > 4096) {
      return false;
    }
    if (programming()) {
      if (!programmer::validInput(text, m_programmer.format.base)) {
        return false;
      }
    } else {
      // Scientific function names can arrive one letter at a time.
      const bool letter = scientific() && text.size() == 1 && std::isalpha(static_cast<unsigned char>(text.front()));
      const auto type = inputType(text, m_editor.decimal);
      if (!letter && (type == InputType::Invalid || (!scientific() && type == InputType::Scientific))) {
        m_offer.clear();
        if (!scientific() && type == InputType::Scientific) {
          if (m_historyOpen && !m_sideBySide) {
            toggleHistory();
          }
          m_offer = text;
        }
        refresh();
        return false;
      }
    }
    return m_editor.prepareInsertion(*m_input, text, m_state == State::Accepted);
  }

  void Window::switchMode(Mode mode) {
    if (m_editor.mode == mode) {
      return;
    }
    m_editor.resetPrefix();
    if (m_dispatcher.focusedArea() != m_modes.focusArea()) {
      m_dispatcher.setFocus(m_input->inputArea());
    }
    m_drafts[m_editor.mode] = {draft(), std::move(m_draftId)};
    m_editor.mode = mode;
    const auto& saved = m_drafts[m_editor.mode];
    const auto& next = scientific() && saved.expression.empty() ? m_drafts[Mode::Basic] : saved;
    m_input->setValue(next.expression);
    changed(m_input->value(), next.id);
  }

  void Window::openScientific() {
    auto expression = std::move(m_offer);
    switchMode(Mode::Scientific);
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

  void Window::recall(std::string value, bool replace) {
    if (programming()) {
      const auto number = programmer::decimal(value, m_programmer.format);
      if (!number) {
        show(message(number.error()), true);
        return;
      }
      value = m_programmer.format.print(*number);
    }
    m_dispatcher.setFocus(m_input->inputArea());
    if (replace || m_state == State::Accepted || m_input->value().empty()) {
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

  void Window::press(const std::string& key) {
    m_dispatcher.setFocus(m_input->inputArea());
    if (key == "=") {
      submit();
    } else if (key == "backspace") {
      m_dispatcher.keyEvent(XKB_KEY_BackSpace, 0, 0, true, false);
      m_dispatcher.keyEvent(XKB_KEY_BackSpace, 0, 0, false, false);
    } else {
      m_editor.insert(*m_input, key, m_state == State::Accepted);
    }
  }

  void Window::changed(const std::string& expression, DraftRef id) {
    m_offer.clear();
    m_debounce.stop();
    m_evaluator.cancel();
    m_draftId = std::move(id);
    m_state = State::Editing;
    m_preview.reset();
    show(expression.empty() ? "0" : "");
    if (!expression.empty()) {
      if (scientific() && inputType(expression, m_editor.decimal) == InputType::Invalid) {
        m_preview = std::unexpected(Problem{Problem::Kind::Invalid});
        return;
      }
      m_debounce.start(75ms, [this] { preview(); });
    }
  }

  void Window::preview() {
    const auto& expression = m_input->value();
    if (!programming() && !m_draftId && (expression.contains("Ans") || expression.contains("ans"))) {
      m_draftId = std::make_shared<DraftId>();
    }
    m_evaluator.preview(expression, programming() ? Evaluation{m_programmer.format} : Evaluation{m_angle}, m_draftId);
  }

  void Window::submit() {
    if (m_input->value().empty() || m_state != State::Editing) {
      return;
    }
    if (!m_preview) {
      m_state = State::Submitting;
      if (m_debounce.active()) {
        m_debounce.stop();
        preview();
      }
      show(i18n::tr("calculator.calculating"));
    } else if (*m_preview) {
      m_evaluator.accept();
      const auto& expression = m_input->value();
      Entry entry{expression, m_preview->value()};
      if (scientific() && (expression.contains("sin") || expression.contains("cos") || expression.contains("tan"))) {
        entry.context = m_angle;
      } else if (programming()) {
        entry.context = m_programmer.format;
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
    } else if (programming() && m_preview->error().kind == Problem::Kind::Overflow) {
      show(message(m_preview->error()), true);
    }
  }

  std::string Window::message(const Problem& problem) const {
    switch (problem.kind) {
    case Problem::Kind::Parentheses:
      return i18n::tr("calculator.parentheses");
    case Problem::Kind::MissingValue:
      return i18n::tr("calculator.missing-value");
    case Problem::Kind::Timeout:
      return i18n::tr("calculator.timeout");
    case Problem::Kind::TooLong:
      return i18n::tr("calculator.too-long");
    case Problem::Kind::NonInteger:
      return i18n::tr("calculator.integer");
    case Problem::Kind::Overflow:
      return i18n::tr("calculator.overflow");
    case Problem::Kind::DivisionByZero:
      return i18n::tr("calculator.zero");
    case Problem::Kind::Shift:
      return i18n::tr("calculator.shift", "max", m_programmer.format.bits - 1);
    case Problem::Kind::Invalid:
      return problem.reason.empty() ? i18n::tr("calculator.invalid") : problem.reason;
    }
    return {};
  }

  void Window::showAnswer() {
    const auto& answer = m_preview->value();
    show(answer.approximate ? "≈ " + answer.text : answer.text);
  }

  void Window::show(std::string text, bool error) {
    m_text = std::move(text);
    m_error = error;
    if (programming()) {
      std::optional<programmer::Word> number;
      if (!error && m_preview && *m_preview) {
        const auto result = programmer::decimal(m_preview->value().recall, m_programmer.format);
        if (result) {
          number = *result;
        }
      } else if (!error && m_input->value().empty()) {
        number = 0;
      }
      m_programmer.show(number, m_text);
    }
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
