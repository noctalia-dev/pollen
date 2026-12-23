#include "scripting/ui/controls/input_wrapper.h"

#include "core/input/keybind_matcher.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/ui_tree_props.h"

#include <functional>
#include <linux/input-event-codes.h>
#include <utility>

namespace ui {
  namespace {

    // InputArea never self-sizes; box/image mirror explicit sizes, but a
    // content-sized flex needs its child measurement forwarded.
    class ClickWrap final : public InputArea {
    protected:
      LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
        if (!children().empty()) {
          const LayoutSize measured = children().front()->measure(renderer, constraints);
          setSize(measured.width, measured.height);
          return measured;
        }
        return InputArea::doMeasure(renderer, constraints);
      }

      void doArrange(Renderer& renderer, const LayoutRect& rect) override {
        setPosition(rect.x, rect.y);
        setSize(rect.width, rect.height);
        if (!children().empty()) {
          children().front()->arrange(
              renderer, LayoutRect{.x = 0.0F, .y = 0.0F, .width = rect.width, .height = rect.height}
          );
        }
      }
    };

    void wireWrapperActivation(InputArea* inputArea, const std::function<void()>& sink) {
      // A wrapper created hover-only starts with an empty button mask.
      inputArea->setAcceptedButtons(InputArea::buttonMask(BTN_LEFT));
      inputArea->setOnClick([sink](const InputArea::PointerData&) { sink(); });
      inputArea->setFocusable(true);
      inputArea->setOnKeyDown([sink](const InputArea::KeyData& key) {
        if (key.pressed && KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
          sink();
        }
      });
    }

    // Wrapper input handlers deviate from the retain-absent-props default:
    // when onClick/onHover disappears while the other callback keeps the
    // wrapper alive, the stale handler must go with it; a retained one would
    // leave an invisible node that swallows clicks and sits in tab order as a
    // keyboard-activatable ghost.
    void clearWrapperActivation(InputArea* inputArea) {
      inputArea->setAcceptedButtons(0);
      inputArea->setFocusable(false);
      inputArea->setOnClick(nullptr);
      inputArea->setOnKeyDown(nullptr);
      // setOnClick(fn) auto-selects the pointer cursor; drop it with the click.
      inputArea->setCursorShape(0);
    }

    void clearWrapperHover(InputArea* inputArea) {
      inputArea->setOnEnter(nullptr);
      inputArea->setOnLeave(nullptr);
    }

  } // namespace

  bool wantsInputWrapper(InputWrapper wrapper, const UiTreeNode& desired) {
    switch (wrapper) {
    case InputWrapper::None:
      return false;
    case InputWrapper::Activation:
      return callbackProp(desired, "onClick") != nullptr
          || callbackProp(desired, "onHover") != nullptr
          || strProp(desired, "tooltip") != nullptr;
    case InputWrapper::PointerTracking:
      return callbackProp(desired, "onPointerMove") != nullptr || callbackProp(desired, "onPointerLeave") != nullptr;
    }
    return false;
  }

  bool inputWrapperMismatch(InputWrapper wrapper, const UiTreeNode& desired, Node& node) {
    return wrapper != InputWrapper::None && wantsInputWrapper(wrapper, desired) != (inputAreaOf(node) != nullptr);
  }

  std::unique_ptr<Node>
  wrapInInputArea(InputWrapper wrapper, const UiTreeNode& desired, std::unique_ptr<Node> control) {
    const bool acceptClicks = wrapper == InputWrapper::Activation && callbackProp(desired, "onClick") != nullptr;
    auto inputArea = std::make_unique<ClickWrap>();
    // A hover-only wrapper must not swallow clicks meant for ancestors.
    inputArea->setAcceptedButtons(acceptClicks ? InputArea::buttonMask(BTN_LEFT) : 0);
    if (acceptClicks) {
      inputArea->setFocusable(true);
    }
    inputArea->addChild(std::move(control));
    return inputArea;
  }

  void ActivationCallbacks::sync(ControlEvents& events, Node& node, const UiTreeNode& desired) {
    InputArea* inputArea = inputAreaOf(node);
    if (inputArea == nullptr) {
      return; // no callbacks: inputWrapperMismatch rebuilds instead of rewiring
    }
    if (const std::string* onClick = callbackProp(desired, "onClick"); onClick != nullptr) {
      if (*onClick != m_onClick) {
        m_onClick = *onClick;
        wireWrapperActivation(inputArea, [&events, name = m_onClick] { events.emit(ControlCallback{name}); });
      }
    } else if (!m_onClick.empty()) {
      m_onClick.clear();
      clearWrapperActivation(inputArea);
    }
    if (const std::string* onHover = callbackProp(desired, "onHover"); onHover != nullptr) {
      if (*onHover != m_onHover) {
        events.releaseHover(&node);
        m_onHover = *onHover;
        inputArea->setOnEnter([&events, name = m_onHover, key = desired.key,
                               node = &node](const InputArea::PointerData&) { events.openHover(name, key, node); });
        inputArea->setOnLeave([&events, node = &node] { events.releaseHover(node); });
      }
    } else if (!m_onHover.empty()) {
      events.releaseHover(&node);
      m_onHover.clear();
      clearWrapperHover(inputArea);
    }
    // Unconditional so a dropped tooltip clears on the retained InputArea.
    // Empty routes to clearTooltip().
    const std::string* tooltip = strProp(desired, "tooltip");
    if (tooltip != nullptr && !tooltip->empty()) {
      inputArea->setTooltip(*tooltip);
    } else {
      inputArea->clearTooltip();
    }
  }

} // namespace ui
