#pragma once

#include "core/timer_manager.h"
#include "evaluator.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/window_controls.h"
#include "wayland/toplevel_surface.h"

#include <vector>

class Box;
class Flex;
class Input;
class Button;
class InputArea;
class SelectableLabel;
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
    struct Key {
      std::string value;
      Button* button;
      std::vector<std::uint32_t> held;
      Timer release;
    };

    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    void highlightKey(const KeyboardEvent& event, std::string_view value);
    void build();
    void prepare(bool layout);
    void press(const std::string& key);
    void insert(std::string text);
    void resumeEditing();
    void showAnswer();
    void negate();
    void changed(const std::string& expression);
    void submit();
    void evaluated(Result result);
    void show(std::string text, bool error = false);
    void copy();

    WaylandConnection& m_connection;
    RenderContext& m_render;
    AnimationManager m_animations;
    ToplevelSurface m_surface;
    InputDispatcher m_dispatcher;
    std::unique_ptr<Box> m_root;
    InputArea* m_drag = nullptr;
    ui::WindowControls m_controls;
    Flex* m_heading = nullptr;
    Flex* m_controlsRow = nullptr;
    Box* m_display = nullptr;
    Input* m_input = nullptr;
    SelectableLabel* m_output = nullptr;
    Button* m_copy = nullptr;
    std::vector<Key> m_keys;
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
