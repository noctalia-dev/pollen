#pragma once

#include "render/scene/input_area.h"

#include <cstdint>
#include <memory>
#include <string>

namespace ui {

  class ControlEvents;
  struct UiTreeNode;

  // Which props put an InputArea around a control that takes no input itself.
  enum class InputWrapper : std::uint8_t {
    None,
    Activation,      // onClick, onHover, tooltip
    PointerTracking, // onPointerMove, onPointerLeave
  };

  bool wantsInputWrapper(InputWrapper wrapper, const UiTreeNode& desired);
  // Whether a retained node has to be rebuilt because a render flips the need for its wrapper.
  bool inputWrapperMismatch(InputWrapper wrapper, const UiTreeNode& desired, Node& node);
  std::unique_ptr<Node> wrapInInputArea(InputWrapper wrapper, const UiTreeNode& desired, std::unique_ptr<Node> control);

  // The wrapper around a control, or null when it has none.
  inline InputArea* inputAreaOf(Node& node) { return dynamic_cast<InputArea*>(&node); }

  // The control behind a node of a wrappable type.
  template <typename Control> Control& controlOf(Node& node) {
    if (InputArea* wrapper = inputAreaOf(node)) {
      return static_cast<Control&>(*wrapper->children().front());
    }
    return static_cast<Control&>(node);
  }

  // onClick/onHover/tooltip wiring of an InputWrapper::Activation control.
  class ActivationCallbacks {
  public:
    void sync(ControlEvents& events, Node& node, const UiTreeNode& desired);

  private:
    std::string m_onClick; // last-wired targets
    std::string m_onHover;
  };

} // namespace ui
