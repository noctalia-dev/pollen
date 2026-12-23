#pragma once

#include "scripting/ui/controls/input_wrapper.h"

#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_set>

class Node;
class Renderer;

namespace ui {

  struct ControlContext;
  struct UiTreeNode;

  // Applies a node's own props to its control on every render and wires its callbacks. A binding
  // with state (last-wired callback names, last-applied values) keeps it as members: each control
  // gets its own copy, which moves with the control, so handlers must not capture the binding.
  using ControlBinding =
      std::function<void(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer& renderer)>;

  // The declaration of one ui.* node type.
  struct ControlType {
    std::string_view name;
    // Accepted props besides the common ones every control takes (see UiTreeReconciler).
    std::unordered_set<std::string_view> props;
    std::unique_ptr<Node> (*create)(const ControlContext& ctx) = nullptr;
    // Copied for each new control.
    ControlBinding binding;
    InputWrapper wrapper = InputWrapper::None;
    // The Node that children reconcile into, null for a control that cannot have children.
    Node* (*childContainer)(Node& node) = nullptr;
    // Only available where the host enabled drag and drop.
    bool dragDrop = false;
  };

  // The declarations, by family. Adding a type means adding one to its family's list.
  std::span<const ControlType> containerControls();
  std::span<const ControlType> displayControls();
  std::span<const ControlType> inputControls();
  std::span<const ControlType> pixelStreamControls();

  // Null for an unknown type.
  const ControlType* findControlType(std::string_view name);

  template <typename Control> std::unique_ptr<Node> createDefault(const ControlContext& /*ctx*/) {
    return std::make_unique<Control>();
  }

} // namespace ui
