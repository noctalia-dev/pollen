#include "core/log.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/controls/control_context.h"
#include "scripting/ui/controls/control_type.h"
#include "scripting/ui/ui_tree.h"
#include "scripting/ui/ui_tree_props.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/flex.h"
#include "ui/controls/scroll_view.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace ui {
  namespace {

    constexpr Logger kLog("ui-tree");

    std::optional<FlexAlign> parseAlign(const UiTreeNode& node) {
      const std::string* token = strProp(node, "align");
      if (token == nullptr) {
        return std::nullopt;
      }
      if (*token == "start") {
        return FlexAlign::Start;
      }
      if (*token == "center") {
        return FlexAlign::Center;
      }
      if (*token == "end") {
        return FlexAlign::End;
      }
      if (*token == "stretch") {
        return FlexAlign::Stretch;
      }
      kLog.warn("ui node '{}': unknown align '{}'", node.type, *token);
      return std::nullopt;
    }

    std::optional<FlexJustify> parseJustify(const UiTreeNode& node) {
      const std::string* token = strProp(node, "justify");
      if (token == nullptr) {
        return std::nullopt;
      }
      if (*token == "start") {
        return FlexJustify::Start;
      }
      if (*token == "center") {
        return FlexJustify::Center;
      }
      if (*token == "end") {
        return FlexJustify::End;
      }
      if (*token == "space_between") {
        return FlexJustify::SpaceBetween;
      }
      kLog.warn("ui node '{}': unknown justify '{}'", node.type, *token);
      return std::nullopt;
    }

    constexpr std::size_t kDragPayloadMaxBytes = 16 * 1024;
    constexpr std::size_t kDragIdentifierMaxBytes = 256;
    constexpr std::size_t kDropAcceptsMaxEntries = 16;

    struct DragDropPropError {
      std::string prop;
      std::string reason;
    };

    std::optional<DragDropPropError>
    validateRequiredString(const UiTreeNode& node, const char* key, std::size_t maxBytes) {
      const auto it = node.props.find(key);
      if (it == node.props.end()) {
        return DragDropPropError{.prop = key, .reason = "missing"};
      }
      const auto* value = std::get_if<std::string>(&it->second);
      if (value == nullptr) {
        return DragDropPropError{.prop = key, .reason = "must be a string"};
      }
      if (value->empty()) {
        return DragDropPropError{.prop = key, .reason = "must not be empty"};
      }
      if (value->size() > maxBytes) {
        return DragDropPropError{.prop = key, .reason = "exceeds the size limit"};
      }
      return std::nullopt;
    }

    std::optional<DragDropPropError> validateDragDropProps(const UiTreeNode& node) {
      if (node.type == "drag_source") {
        if (auto error = validateRequiredString(node, "dragType", kDragIdentifierMaxBytes)) {
          return error;
        }
        if (auto error = validateRequiredString(node, "payload", kDragPayloadMaxBytes)) {
          return error;
        }
      } else if (node.type == "drop_zone") {
        if (auto error = validateRequiredString(node, "value", kDragIdentifierMaxBytes)) {
          return error;
        }
        if (auto error = validateRequiredString(node, "onDrop", kDragIdentifierMaxBytes)) {
          return error;
        }
        const auto acceptsIt = node.props.find("accepts");
        if (acceptsIt == node.props.end()) {
          return DragDropPropError{.prop = "accepts", .reason = "missing"};
        }
        const auto* accepts = std::get_if<std::vector<std::string>>(&acceptsIt->second);
        if (accepts == nullptr) {
          return DragDropPropError{.prop = "accepts", .reason = "must be a string array"};
        }
        if (accepts->size() > kDropAcceptsMaxEntries) {
          return DragDropPropError{.prop = "accepts", .reason = "has too many entries"};
        }
        for (const auto& accepted : *accepts) {
          if (accepted.empty()) {
            return DragDropPropError{.prop = "accepts", .reason = "contains an empty entry"};
          }
          if (accepted.size() > kDragIdentifierMaxBytes) {
            return DragDropPropError{.prop = "accepts", .reason = "contains an over-limit entry"};
          }
        }
      }
      if (node.props.contains("enabled") && boolProp(node, "enabled") == nullptr) {
        return DragDropPropError{.prop = "enabled", .reason = "must be a boolean"};
      }
      return std::nullopt;
    }

    // ui.* flex containers default to stretching children across the cross axis
    // (like CSS flexbox), so a column fills its width without every plugin having
    // to say so. Override per node with `align`. (Flex's own C++ default is
    // Center, which the native shell relies on; only the ui.* layer changes.)
    std::unique_ptr<Node> createFlex(std::unique_ptr<Flex> flex, FlexDirection direction) {
      flex->setDirection(direction);
      flex->setAlign(FlexAlign::Stretch);
      return flex;
    }

    // gap / padding / align / justify, shared by every container.
    void applyFlexLayout(const ControlContext& ctx, Flex& flex, const UiTreeNode& desired) {
      // Style and layout props reset to the ui.* defaults when dropped: a
      // retained node reused for a different section must not keep the old
      // section's styling. This mirrors the tooltip rule (a dropped tooltip
      // clears on the retained node).
      if (const double* gap = numProp(desired, "gap")) {
        flex.setGap(ctx.scaled(*gap));
      } else {
        flex.setGap(0.0F);
      }
      const double* padding = numProp(desired, "padding");
      const double* paddingV = numProp(desired, "paddingV");
      const double* paddingH = numProp(desired, "paddingH");
      if (padding != nullptr || paddingV != nullptr || paddingH != nullptr) {
        const float fallback = padding != nullptr ? ctx.scaled(*padding) : 0.0F;
        flex.setPadding(
            paddingV != nullptr ? ctx.scaled(*paddingV) : fallback,
            paddingH != nullptr ? ctx.scaled(*paddingH) : fallback
        );
      } else {
        flex.setPadding(0.0F);
      }
      if (auto align = parseAlign(desired)) {
        flex.setAlign(*align);
      } else {
        // ui.* flex containers default to stretching children across the
        // cross axis (see createFlex).
        flex.setAlign(FlexAlign::Stretch);
      }
      if (auto justify = parseJustify(desired)) {
        flex.setJustify(*justify);
      } else {
        flex.setJustify(FlexJustify::Start);
      }
    }

    // Style and size of the Flex containers other than the drop zone.
    void applyFlexSurface(const ControlContext& ctx, Flex& flex, const UiTreeNode& desired) {
      if (auto fill = parseColor(desired, "fill")) {
        flex.setFill(*fill);
      } else {
        flex.clearFill();
      }
      if (const double* radius = numProp(desired, "radius")) {
        flex.setRadius(ctx.scaled(*radius));
      } else {
        // clearRadius, not setRadius(0): setRadius would create the
        // background RectNode even for containers that never had styling.
        flex.clearRadius();
      }
      if (auto border = parseColor(desired, "border")) {
        const double* borderWidth = numProp(desired, "borderWidth");
        flex.setBorder(*border, borderWidth != nullptr ? ctx.scaled(*borderWidth) : Style::borderWidth);
      } else {
        flex.clearBorder();
      }
      // `width` pins min and max together; without it, min comes from
      // `minWidth` (or 0) and max is unconstrained (0).
      const double* minWidth = numProp(desired, "minWidth");
      const double* minHeight = numProp(desired, "minHeight");
      if (const double* width = numProp(desired, "width")) {
        flex.setMinWidth(ctx.scaled(*width));
        flex.setMaxWidth(ctx.scaled(*width));
      } else {
        flex.setMinWidth(minWidth != nullptr ? ctx.scaled(*minWidth) : 0.0F);
        flex.setMaxWidth(0.0F);
      }
      if (const double* height = numProp(desired, "height")) {
        flex.setMinHeight(ctx.scaled(*height));
        flex.setMaxHeight(ctx.scaled(*height));
      } else {
        flex.setMinHeight(minHeight != nullptr ? ctx.scaled(*minHeight) : 0.0F);
        flex.setMaxHeight(0.0F);
      }
    }

    // ui.row and ui.column.
    class FlexBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        auto& flex = controlOf<Flex>(node);
        applyFlexLayout(ctx, flex, desired);
        applyFlexSurface(ctx, flex, desired);
        m_wrapper.sync(ctx.events, node, desired);
      }

    private:
      ActivationCallbacks m_wrapper;
    };

    class DragSourceBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        auto* source = static_cast<DragSource*>(&node);
        if (auto error = validateDragDropProps(desired)) {
          kLog.warn(
              "ui tree: '{}' key '{}': prop '{}' {}; control disabled", desired.type,
              desired.key.empty() ? "<unkeyed>" : desired.key, error->prop, error->reason
          );
          source->setDragType({});
          source->setPayload({});
          source->setEnabled(false);
        } else {
          source->setDragType(*strProp(desired, "dragType"));
          source->setPayload(*strProp(desired, "payload"));
          source->setEnabled(boolProp(desired, "enabled") == nullptr || *boolProp(desired, "enabled"));
        }
        const std::string* tooltip = strProp(desired, "tooltip");
        if (tooltip == nullptr) {
          warnMistypedOptionalProp(desired, "tooltip", "a string");
        }
        source->setTooltip(tooltip != nullptr ? *tooltip : "");
        const double* previewAncestor = numProp(desired, "previewAncestor");
        if (previewAncestor == nullptr) {
          warnMistypedOptionalProp(desired, "previewAncestor", "an integer from 0 to 8");
          source->setPreviewAncestor(0);
        } else if (
            *previewAncestor < 0.0 || *previewAncestor > 8.0 || std::floor(*previewAncestor) != *previewAncestor
        ) {
          kLog.warn("ui tree: 'drag_source' key '{}': previewAncestor expects an integer from 0 to 8", desired.key);
          source->setPreviewAncestor(0);
        } else {
          source->setPreviewAncestor(static_cast<std::size_t>(*previewAncestor));
        }
        const bool* liftFromLayout = boolProp(desired, "liftFromLayout");
        if (liftFromLayout == nullptr) {
          warnMistypedOptionalProp(desired, "liftFromLayout", "a boolean");
        }
        source->setLiftFromLayout(liftFromLayout != nullptr && *liftFromLayout);
        const bool* grabCursor = boolProp(desired, "grabCursor");
        if (grabCursor == nullptr) {
          warnMistypedOptionalProp(desired, "grabCursor", "a boolean");
        }
        source->setGrabCursor(grabCursor == nullptr || *grabCursor);
        if (const std::string* onClick = callbackProp(desired, "onClick"); onClick != nullptr) {
          if (*onClick != m_onClick) {
            m_onClick = *onClick;
            source->setOnClick([&events = ctx.events, name = m_onClick] { events.emit(ControlCallback{name}); });
          }
        } else if (!m_onClick.empty()) {
          m_onClick.clear();
          source->setOnClick(nullptr);
        }

        applyFlexLayout(ctx, *source, desired);
        applyFlexSurface(ctx, *source, desired);
      }

    private:
      std::string m_onClick; // last-wired target
    };

    void applyDropZone(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      auto* zone = static_cast<DropZone*>(&node);
      if (auto error = validateDragDropProps(desired)) {
        kLog.warn(
            "ui tree: '{}' key '{}': prop '{}' {}; control disabled", desired.type,
            desired.key.empty() ? "<unkeyed>" : desired.key, error->prop, error->reason
        );
        zone->setAccepts({});
        zone->setValue({});
        zone->setOnDrop({});
        zone->setEnabled(false);
      } else {
        zone->setAccepts(*strArrayProp(desired, "accepts"));
        zone->setValue(*strProp(desired, "value"));
        zone->setOnDrop(*strProp(desired, "onDrop"));
        zone->setEnabled(boolProp(desired, "enabled") == nullptr || *boolProp(desired, "enabled"));
      }
      const bool* expandOnDrag = boolProp(desired, "expandOnDrag");
      if (expandOnDrag == nullptr) {
        warnMistypedOptionalProp(desired, "expandOnDrag", "a boolean");
      }
      zone->setExpandOnDrag(expandOnDrag != nullptr && *expandOnDrag);
      const double* hitSlop = numProp(desired, "hitSlop");
      if (hitSlop == nullptr) {
        warnMistypedOptionalProp(desired, "hitSlop", "a number");
      }
      zone->setHitSlop(hitSlop != nullptr ? ctx.scaled(std::max(0.0, *hitSlop)) : 0.0F);
      const std::string* direction = strProp(desired, "direction");
      if (direction == nullptr) {
        warnMistypedOptionalProp(desired, "direction", R"("column" or "row")");
        zone->setDirection(FlexDirection::Vertical);
      } else if (*direction == "column") {
        zone->setDirection(FlexDirection::Vertical);
      } else if (*direction == "row") {
        zone->setDirection(FlexDirection::Horizontal);
      } else {
        kLog.warn("ui tree: 'drop_zone' key '{}': unknown direction '{}'", desired.key, *direction);
        zone->setDirection(FlexDirection::Vertical);
      }

      applyFlexLayout(ctx, *zone, desired);
      if (auto fill = parseColor(desired, "fill")) {
        zone->setZoneFill(*fill);
      } else {
        zone->clearZoneFill();
      }
      if (const double* radius = numProp(desired, "radius")) {
        zone->setZoneRadius(Style::scaledRadius(static_cast<float>(*radius), ctx.scale));
      } else {
        zone->clearZoneRadius(Style::scaledRadiusSm(ctx.scale));
      }
      if (auto border = parseColor(desired, "border")) {
        const double* borderWidth = numProp(desired, "borderWidth");
        zone->setZoneBorder(*border, borderWidth != nullptr ? ctx.scaled(*borderWidth) : Style::borderWidth);
      } else {
        zone->clearZoneBorder();
      }
      // Sizes the collapsed state from `width`/`height`. Min/max stay with the
      // zone while they are set: setCollapsedWidth feeds them through
      // applyAnimatedWidth/Height, which leaves the expanded size alone during an
      // expandOnDrag hover, so a re-render mid-drag must not pin them back to the
      // collapsed size. Only when the size prop is dropped do we reset min/max
      // from `minWidth`/`minHeight` (or 0), max unconstrained.
      const double* width = numProp(desired, "width");
      const double* height = numProp(desired, "height");
      zone->setCollapsedWidth(width != nullptr ? ctx.scaled(*width) : 0.0F);
      zone->setCollapsedHeight(height != nullptr ? ctx.scaled(*height) : 0.0F);
      if (width == nullptr) {
        const double* minWidth = numProp(desired, "minWidth");
        zone->setMinWidth(minWidth != nullptr ? ctx.scaled(*minWidth) : 0.0F);
        zone->setMaxWidth(0.0F);
      }
      if (height == nullptr) {
        const double* minHeight = numProp(desired, "minHeight");
        zone->setMinHeight(minHeight != nullptr ? ctx.scaled(*minHeight) : 0.0F);
        zone->setMaxHeight(0.0F);
      }
    }

    std::unique_ptr<Node> createScroll(const ControlContext& /*ctx*/) {
      auto scroll = std::make_unique<ScrollView>();
      // A plugin layout has no known margin for the scrollbar.
      scroll->setScrollbarInside(true);
      scroll->setViewportPaddingH(Style::spaceXs);
      scroll->content()->setAlign(FlexAlign::Stretch); // match the ui.* column/row default
      return scroll;
    }

    class ScrollBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* scroll = static_cast<ScrollView*>(&node);
        scroll->setContentScale(ctx.scale);
        // Dropped style props reset to the defaults, as in applyFlexLayout.
        if (auto fill = parseColor(desired, "fill")) {
          scroll->setFill(*fill);
        } else {
          scroll->clearFill();
        }
        if (const double* radius = numProp(desired, "radius")) {
          scroll->setRadius(ctx.scaled(*radius));
        } else {
          // ScrollView's default radius is scaledRadiusMd(), not 0: resetting
          // to 0 on the first render would square off every scroll that only
          // sets a fill.
          scroll->setRadius(Style::scaledRadiusMd());
        }
        if (auto border = parseColor(desired, "border")) {
          const double* borderWidth = numProp(desired, "borderWidth");
          scroll->setBorder(*border, borderWidth != nullptr ? ctx.scaled(*borderWidth) : 1.0F);
        } else {
          scroll->clearBorder();
        }
        if (const bool* stickToBottom = boolProp(desired, "stickToBottom")) {
          scroll->setStickToBottom(*stickToBottom);
        } else {
          scroll->setStickToBottom(false);
        }
        if (const std::string* onScroll = strProp(desired, "onScroll");
            onScroll != nullptr && *onScroll != m_onScroll) {
          m_onScroll = *onScroll;
          scroll->setOnScrollChanged([&events = ctx.events, name = m_onScroll, scroll](float offset) {
            events.emit(ControlCallback{name, std::format("{}", offset), std::format("{}", scroll->maxScrollOffset())});
          });
        }
        if (const double* scrollToBottomRev = numProp(desired, "scrollToBottomRev");
            scrollToBottomRev && (!m_scrollToBottomRev.has_value() || *m_scrollToBottomRev != *scrollToBottomRev)) {
          m_scrollToBottomRev = *scrollToBottomRev;
          // Deferred: children reconcile after this binding, so an immediate
          // setScrollOffset would clamp against the previous scroll extent.
          scroll->requestScrollToBottom();
        }

        // gap / padding / align / justify configure the inner content Flex that
        // hosts the children.
        applyFlexLayout(ctx, *scroll->content(), desired);
        if (width != nullptr) {
          scroll->setMinWidth(ctx.scaled(*width));
          scroll->setMaxWidth(ctx.scaled(*width));
        } else {
          scroll->setMinWidth(0.0F);
          scroll->setMaxWidth(0.0F);
        }
        if (height != nullptr) {
          scroll->setMinHeight(ctx.scaled(*height));
          scroll->setMaxHeight(ctx.scaled(*height));
        } else {
          scroll->setMinHeight(0.0F);
          scroll->setMaxHeight(0.0F);
        }
      }

    private:
      std::optional<double> m_scrollToBottomRev; // last applied
      std::string m_onScroll;                    // last-wired target
    };

    Node* flexOf(Node& node) { return &controlOf<Flex>(node); }
    Node* itself(Node& node) { return &node; }

  } // namespace

  std::span<const ControlType> containerControls() {
    static const std::array kTypes = {
        ControlType{
            .name = "column",
            .props =
                {"height", "gap", "padding", "paddingH", "paddingV", "align", "justify", "fill", "radius", "border",
                 "borderWidth", "minWidth", "minHeight", "onClick", "onHover", "tooltip", "clip"},
            .create =
                [](const ControlContext&) { return createFlex(std::make_unique<Flex>(), FlexDirection::Vertical); },
            .binding = FlexBinding{},
            .wrapper = InputWrapper::Activation,
            .childContainer = flexOf,
        },
        ControlType{
            .name = "row",
            .props =
                {"height", "gap", "padding", "paddingH", "paddingV", "align", "justify", "fill", "radius", "border",
                 "borderWidth", "minWidth", "minHeight", "onClick", "onHover", "tooltip", "clip"},
            .create =
                [](const ControlContext&) { return createFlex(std::make_unique<Flex>(), FlexDirection::Horizontal); },
            .binding = FlexBinding{},
            .wrapper = InputWrapper::Activation,
            .childContainer = flexOf,
        },
        ControlType{
            .name = "scroll",
            .props =
                {"height", "fill", "radius", "border", "borderWidth", "gap", "padding", "paddingH", "paddingV", "align",
                 "justify", "stickToBottom", "onScroll", "scrollToBottomRev", "revealKey"},
            .create = createScroll,
            .binding = ScrollBinding{},
            .childContainer = [](Node& node) -> Node* { return static_cast<ScrollView&>(node).content(); },
        },
        ControlType{
            .name = "drag_source",
            .props = {"height",         "gap",        "padding", "paddingH", "paddingV",    "align",
                      "justify",        "fill",       "radius",  "border",   "borderWidth", "minWidth",
                      "minHeight",      "dragType",   "payload", "enabled",  "tooltip",     "previewAncestor",
                      "liftFromLayout", "grabCursor", "onClick", "clip"},
            .create = [](
                          const ControlContext& ctx
                      ) { return createFlex(std::make_unique<DragSource>(&ctx.dragDrop), FlexDirection::Horizontal); },
            .binding = DragSourceBinding{},
            .childContainer = itself,
            .dragDrop = true,
        },
        ControlType{
            .name = "drop_zone",
            .props = {"height", "gap",    "padding",   "paddingH",    "paddingV",     "align",     "justify",
                      "fill",   "radius", "border",    "borderWidth", "minWidth",     "minHeight", "accepts",
                      "value",  "onDrop", "direction", "enabled",     "expandOnDrag", "hitSlop",   "clip"},
            .create = [](
                          const ControlContext& ctx
                      ) { return createFlex(std::make_unique<DropZone>(&ctx.dragDrop), FlexDirection::Vertical); },
            .binding = applyDropZone,
            .childContainer = itself,
            .dragDrop = true,
        },
    };
    return kTypes;
  }

} // namespace ui
