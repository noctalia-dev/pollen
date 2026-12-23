#include "scripting/ui/ui_tree_reconciler.h"

#include "core/log.h"
#include "scripting/ui/controls/control_type.h"
#include "scripting/ui/ui_tree.h"
#include "scripting/ui/ui_tree_props.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/flex.h"
#include "ui/controls/scroll_view.h"
#include "ui/drag_drop_controller.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace ui {
  namespace {

    constexpr Logger kLog("ui-tree");

    // Props accepted by every control. The transforms affect painting, hit-testing, and bounds only:
    // layout never reflows, so scripts can drive them per frame for slides, marquees, and reveals.
    // `clip` is intentionally not here: only Flex-backed containers expose a scriptable clip-children
    // flag. Label resets clipping on text changes, and Image/Scroll enable it themselves.
    const std::unordered_set<std::string_view> kCommonProps = {"width",      "flexGrow",   "opacity", "visible",
                                                               "translateX", "translateY", "scale",   "scaleX",
                                                               "scaleY",     "rotation"};

    // An unknown prop is a loud skip, not a silent no-op, so typos in plugin code surface immediately.
    void warnUnknownProps(const ControlType& type, const UiTreeNode& desired) {
      for (const auto& [key, value] : desired.props) {
        (void)value;
        if (!type.props.contains(key) && !kCommonProps.contains(key)) {
          kLog.warn("ui tree: '{}' has no prop '{}', ignored", desired.type, key);
        }
      }
    }

    void applyCommonProps(const ControlContext& ctx, const ControlType& type, Node& node, const UiTreeNode& desired) {
      if (const bool* visible = boolProp(desired, "visible")) {
        if (!*visible) {
          ctx.dragDrop.cancelIfParticipantIn(&node);
        }
        node.setVisible(*visible);
      }
      if (const double* opacity = numProp(desired, "opacity")) {
        const float clamped = std::clamp(static_cast<float>(*opacity), 0.0F, 1.0F);
        if (desired.type == "drag_source") {
          static_cast<DragSource&>(node).setSourceOpacity(clamped);
        } else {
          node.setOpacity(clamped);
        }
      }
      if (const double* grow = numProp(desired, "flexGrow")) {
        node.setFlexGrow(static_cast<float>(*grow));
      }
      if (const double* rotation = numProp(desired, "rotation")) {
        if (std::isfinite(*rotation)) {
          node.setRotation(static_cast<float>(*rotation) * kDegreesToRadians);
        } else {
          kLog.warn(
              "ui tree: '{}' key '{}': prop 'rotation' expects a number of degrees; ignored", desired.type,
              desired.key.empty() ? "<unkeyed>" : desired.key
          );
        }
      } else {
        warnMistypedOptionalProp(desired, "rotation", "a number of degrees");
      }
      const double* translateX = numProp(desired, "translateX");
      const double* translateY = numProp(desired, "translateY");
      if (translateX == nullptr) {
        warnMistypedOptionalProp(desired, "translateX", "a number");
      }
      if (translateY == nullptr) {
        warnMistypedOptionalProp(desired, "translateY", "a number");
      }
      if (translateX != nullptr || translateY != nullptr) {
        const float x = translateX != nullptr ? ctx.scaled(*translateX) : node.translateX();
        const float y = translateY != nullptr ? ctx.scaled(*translateY) : node.translateY();
        node.setTranslate(x, y);
      }
      // Shared validation for the three positive scale props; `set` receives the
      // finite, positive value and leaves the node untouched when it is invalid.
      const auto applyPositiveScale = [&desired](const char* key, auto&& set) {
        const double* value = numProp(desired, key);
        if (value == nullptr) {
          warnMistypedOptionalProp(desired, key, "a positive number");
          return;
        }
        if (!std::isfinite(*value) || *value <= 0.0) {
          kLog.warn(
              "ui tree: '{}' key '{}': prop '{}' expects a positive number; ignored", desired.type,
              desired.key.empty() ? "<unkeyed>" : desired.key, key
          );
          return;
        }
        set(static_cast<float>(*value));
      };
      applyPositiveScale("scale", [&node](float value) { node.setScale(value); });
      applyPositiveScale("scaleX", [&node](float value) { node.setScale(value, node.scaleY()); });
      applyPositiveScale("scaleY", [&node](float value) { node.setScale(node.scaleX(), value); });
      // Only Flex-backed containers own a scriptable clip-children flag; controls
      // such as Label, Image, and Scroll manage clipping themselves.
      if (type.props.contains("clip")) {
        if (const bool* clip = boolProp(desired, "clip")) {
          node.setClipChildren(*clip);
        } else {
          warnMistypedOptionalProp(desired, "clip", "a boolean");
          node.setClipChildren(false);
        }
      }
    }

  } // namespace

  struct UiTreeReconciler::Slot {
    const ControlType* type;
    std::string key;
    Node* node;
    ControlBinding binding;
    std::string revealKey = {}; // last-applied scroll revealKey, empty while no child carries it
    std::vector<Slot> children = {};
  };

  UiTreeReconciler::UiTreeReconciler()
      : m_dragDropController(std::make_unique<DragDropController>()),
        m_context{.events = m_events, .dragDrop = *m_dragDropController} {
    m_dragDropController->setDropCallback(
        [&events = m_events](std::string callback, std::string payload, std::string target) {
          events.emit(ControlCallback{std::move(callback), std::move(payload), std::move(target), false});
        }
    );
  }

  UiTreeReconciler::~UiTreeReconciler() { reset(); }

  void UiTreeReconciler::setScale(float scale) {
    m_context.scale = scale;
    m_dragDropController->setScale(scale);
  }

  void UiTreeReconciler::setDragDropEnabled(bool enabled) {
    if (m_dragDropEnabled == enabled) {
      return;
    }
    if (!enabled) {
      m_dragDropController->cancel();
    }
    m_dragDropEnabled = enabled;
  }

  void UiTreeReconciler::setDragDropOverlayRoot(Node* root) { m_dragDropController->setOverlayRoot(root); }

  void UiTreeReconciler::cancelDragDrop() { m_dragDropController->cancel(); }

  bool UiTreeReconciler::reconcile(Flex& host, const UiTreeNode& tree, Renderer& renderer) {
    std::vector<UiTreeNode> desired;
    desired.push_back(tree); // single root child of the host container
    return syncChildren(host, m_rootSlots, desired, renderer);
  }

  void UiTreeReconciler::reset() {
    m_dragDropController->cancel();
    // The host tree is gone, so any hover or graph pointer session it was
    // reporting has ended. The slots still name it; the Nodes they point at are
    // already freed.
    m_events.closeHover();
    m_events.closePointer();
    m_rootSlots.clear();
  }

  bool UiTreeReconciler::syncChildren(
      Node& parent, std::vector<Slot>& slots, const std::vector<UiTreeNode>& desired, Renderer& renderer
  ) {
    // Fast path: the (type, key) sequence is unchanged, so update props in place.
    bool sequenceMatches = slots.size() == desired.size();
    if (sequenceMatches) {
      for (std::size_t i = 0; i < slots.size(); ++i) {
        if (!canReuse(slots[i], desired[i])) {
          sequenceMatches = false;
          break;
        }
      }
    }

    bool structureChanged = false;
    if (!sequenceMatches) {
      structureChanged = true;
      // Detach the current children, then re-add in desired order, reusing a
      // detached control whose (type, key) matches; everything else is created
      // fresh and unmatched leftovers are dropped.
      struct Detached {
        Slot slot;
        std::unique_ptr<Node> node;
        bool used = false;
      };
      std::vector<Detached> detached;
      detached.reserve(slots.size());
      for (auto& slot : slots) {
        m_dragDropController->cancelIfParticipantIn(slot.node);
        auto owned = parent.removeChild(slot.node);
        detached.push_back(Detached{.slot = std::move(slot), .node = std::move(owned)});
      }
      slots.clear();
      slots.reserve(desired.size());

      for (const auto& want : desired) {
        Detached* match = nullptr;
        for (auto& candidate : detached) {
          if (!candidate.used && canReuse(candidate.slot, want)) {
            match = &candidate;
            break;
          }
        }
        if (match != nullptr) {
          match->used = true;
          Slot slot = std::move(match->slot);
          slot.node = parent.addChild(std::move(match->node));
          slots.push_back(std::move(slot));
          continue;
        }

        const ControlType* type = findControlType(want.type);
        if (type == nullptr) {
          kLog.warn("ui tree: unknown control type '{}', node skipped", want.type);
          continue;
        }
        if (type->dragDrop && !m_dragDropEnabled) {
          kLog.error("ui tree: '{}' is only supported in plugin panels and bar widgets; node skipped", want.type);
          continue;
        }
        auto control = type->create(m_context);
        if (wantsInputWrapper(type->wrapper, want)) {
          control = wrapInInputArea(type->wrapper, want, std::move(control));
        }
        slots.push_back(
            Slot{.type = type, .key = want.key, .node = parent.addChild(std::move(control)), .binding = type->binding}
        );
      }

      for (const auto& leftover : detached) {
        if (leftover.used) {
          continue;
        }
        if (subtreeContains(leftover.slot, m_events.hoverOwner())) {
          m_events.closeHover();
        }
        if (subtreeContains(leftover.slot, m_events.pointerOwner())) {
          m_events.closePointer();
        }
      }
    }

    // Apply props and recurse. With a sequence mismatch slots were rebuilt above
    // and may be shorter than `desired` (unknown types skipped).
    std::size_t slotIndex = 0;
    for (const auto& want : desired) {
      if (slotIndex >= slots.size()) {
        break;
      }
      Slot& slot = slots[slotIndex];
      if (slot.type->name != want.type || slot.key != want.key) {
        continue; // skipped unknown type
      }
      ++slotIndex;
      warnUnknownProps(*slot.type, want);
      applyCommonProps(m_context, *slot.type, *slot.node, want);
      slot.binding(m_context, *slot.node, want, renderer);
      Node* container = slot.type->childContainer != nullptr ? slot.type->childContainer(*slot.node) : nullptr;
      if (!want.children.empty()) {
        if (container == nullptr) {
          kLog.warn("ui tree: '{}' cannot have children, {} dropped", want.type, want.children.size());
        } else {
          structureChanged |= syncChildren(*container, slot.children, want.children, renderer);
        }
      } else if (container != nullptr && !slot.children.empty()) {
        structureChanged |= syncChildren(*container, slot.children, {}, renderer);
      }
      if (want.type == "scroll") {
        syncScrollReveal(slot, want);
      }
    }
    return structureChanged;
  }

  bool UiTreeReconciler::canReuse(const Slot& slot, const UiTreeNode& desired) const {
    return slot.type->name == desired.type
        && slot.key == desired.key
        && !inputWrapperMismatch(slot.type->wrapper, desired, *slot.node)
        && (!slot.type->dragDrop || m_dragDropEnabled);
  }

  bool UiTreeReconciler::subtreeContains(const Slot& slot, const Node* node) {
    if (node == nullptr) {
      return false;
    }
    if (slot.node == node) {
      return true;
    }
    return std::ranges::any_of(slot.children, [&](const Slot& child) { return subtreeContains(child, node); });
  }

  const UiTreeReconciler::Slot*
  UiTreeReconciler::findKeyedSlot(const std::vector<Slot>& slots, const std::string& key) {
    for (const auto& slot : slots) {
      if (slot.key == key) {
        return &slot;
      }
      if (const Slot* match = findKeyedSlot(slot.children, key)) {
        return match;
      }
    }
    return nullptr;
  }

  void UiTreeReconciler::syncScrollReveal(Slot& slot, const UiTreeNode& desired) {
    const std::string* revealKey = strProp(desired, "revealKey");
    if (revealKey == nullptr || revealKey->empty()) {
      slot.revealKey.clear();
      return;
    }
    // Looked up before the unchanged check, so a key whose child is missing is
    // forgotten and the reveal lands on the render that adds or restores it.
    const Slot* target = findKeyedSlot(slot.children, *revealKey);
    if (target == nullptr) {
      slot.revealKey.clear();
      return;
    }
    if (*revealKey == slot.revealKey) {
      return;
    }
    slot.revealKey = *revealKey;
    static_cast<ScrollView*>(slot.node)->requestScrollIntoView(target->node);
  }

} // namespace ui
