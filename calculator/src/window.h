#pragma once

#include "core/timer_manager.h"
#include "evaluator.h"
#include "history/panel.h"
#include "keypad.h"
#include "mode_picker.h"
#include "programmer/panel.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "tooltip.h"
#include "ui/window_controls.h"
#include "wayland/toplevel_surface.h"

#include <array>

class Box;
class Flex;
class Input;
class Button;
class Label;
class InputArea;
class SelectableLabel;
class Segmented;
class TextInputService;
struct KeyboardEvent;
struct PointerEvent;

namespace calc {
  class Window {
  public:
    Window(WaylandConnection& connection, RenderContext& render, TextInputService& textInput);
    ~Window();
    bool running() const { return m_surface.isRunning(); }
    void refresh() { m_surface.requestLayout(); }

  private:
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    bool scientific() const;
    bool programming() const;
    std::string draft() const;
    void changeFormat(programmer::Format next);
    void preview();
    bool acceptInsertion(std::string_view text);
    void switchMode(Mode mode);
    void openScientific();
    void applyFunction(const std::string& key);
    void build();
    void prepare(bool layout);
    void press(const std::string& key);
    void toggleHistory();
    void updateMemory(MemoryAction action);
    void memoryChanged(Result result);
    void recall(std::string value, bool replace = false);
    void resumeEditing();
    void showAnswer();
    void negate();
    void changed(const std::string& expression, DraftRef id = {});
    void submit();
    void evaluated(Result result);
    std::string message(const Problem& problem) const;
    void show(std::string text, bool error = false);
    void copy();

    WaylandConnection& m_connection;
    RenderContext& m_render;
    AnimationManager m_animations;
    ToplevelSurface m_surface;
    InputDispatcher m_dispatcher;
    std::unique_ptr<Box> m_root;
    Tooltip m_tooltip;
    bool m_hintFromKeyboard = false;
    InputArea* m_drag = nullptr;
    ui::WindowControls m_controls;
    Flex* m_heading = nullptr;
    Label* m_title = nullptr;
    Flex* m_controlsRow = nullptr;
    Box* m_display = nullptr;
    Input* m_input = nullptr;
    SelectableLabel* m_output = nullptr;
    Button* m_copy = nullptr;
    Button* m_historyButton = nullptr;
    HistoryPanel m_history;
    Flex* m_panel = nullptr;
    bool m_historyOpen = false;
    bool m_sideBySide = false;
    Label* m_memoryLabel = nullptr;
    std::array<Button*, 5> m_memoryKeys{};
    std::optional<Answer> m_memory;
    bool m_memoryBusy = false;
    Keypad m_keypad;
    ModePicker m_modes;
    Segmented* m_angles = nullptr;
    Angle m_angle = Angle::Degrees;
    struct Draft {
      std::string expression;
      DraftRef id;
    };
    std::array<Draft, 3> m_drafts;
    DraftRef m_draftId;
    Mode m_mode = Mode::Basic;
    programmer::Panel m_programmer;
    Button* m_openScientific = nullptr;
    Button* m_dismiss = nullptr;
    std::string m_offer;
    std::size_t m_ansPrefix = 0;
    Timer m_debounce;
    Timer m_copied;
    enum class State { Editing, Submitting, Accepted };
    State m_state = State::Editing;
    std::optional<Result> m_preview;
    std::string m_text = "0";
    bool m_error = false;
    Evaluator m_evaluator;
    std::string m_decimal;
  };
} // namespace calc
