#include "core/log.h"
#include "render/core/color.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/controls/control_context.h"
#include "scripting/ui/controls/control_type.h"
#include "scripting/ui/ui_tree.h"
#include "scripting/ui/ui_tree_props.h"
#include "ui/controls/button.h"
#include "ui/controls/color_picker.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/segmented.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/controls/toggle.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {
  namespace {

    constexpr Logger kLog("ui-tree");

    std::optional<ButtonVariant> parseButtonVariant(const UiTreeNode& node) {
      const std::string* token = strProp(node, "variant");
      if (token == nullptr) {
        return std::nullopt;
      }
      if (*token == "default") {
        return ButtonVariant::Default;
      }
      if (*token == "primary") {
        return ButtonVariant::Primary;
      }
      if (*token == "secondary") {
        return ButtonVariant::Secondary;
      }
      if (*token == "destructive") {
        return ButtonVariant::Destructive;
      }
      if (*token == "outline") {
        return ButtonVariant::Outline;
      }
      if (*token == "ghost") {
        return ButtonVariant::Ghost;
      }
      kLog.warn("ui node '{}': unknown button variant '{}'", node.type, *token);
      return std::nullopt;
    }

    // Named control-height tier, in unscaled logical pixels. Callers scale it.
    // Distinct from ui.glyph's numeric `size`; use `height` for exact pixels.
    std::optional<float> parseControlSize(const UiTreeNode& node) {
      const std::string* token = strProp(node, "controlSize");
      if (token == nullptr) {
        if (node.props.contains("controlSize")) {
          kLog.warn(
              "ui node '{}': controlSize expects 'sm'/'md'/'lg', not a number - use 'height' for exact pixels",
              node.type
          );
        }
        return std::nullopt;
      }
      if (*token == "sm") {
        return Style::controlHeightSm;
      }
      if (*token == "md") {
        return Style::controlHeight;
      }
      if (*token == "lg") {
        return Style::controlHeightLg;
      }
      kLog.warn("ui node '{}': unknown controlSize '{}'", node.type, *token);
      return std::nullopt;
    }

    // The glyph slot's `rotation` prop, validated the same way as the generic
    // compositing pass: non-finite values (NaN/inf from a plugin) are warned
    // about and dropped instead of reaching the child's transform.
    std::optional<float> validatedRotationProp(const UiTreeNode& node) {
      if (const double* rotation = numProp(node, "rotation")) {
        if (std::isfinite(*rotation)) {
          return static_cast<float>(*rotation) * kDegreesToRadians;
        }
        kLog.warn("ui tree: '{}' node prop 'rotation' expects a number of degrees; ignored", node.type);
      }
      return std::nullopt;
    }

    // The object form of a button's (or segmented option's) `glyph`: a ui.glyph
    // node (name, size, rotation) or a ui.image node (path, width, height,
    // rotation) takes the glyph slot, replacing the previous occupant.
    void applyButtonGlyphNode(
        const ControlContext& ctx, Button& button, const UiTreeNode& glyphNode, float defaultGlyphSize,
        Renderer& renderer
    ) {
      if (glyphNode.type == "glyph") {
        button.clearGlyphImage();
        if (const std::string* name = strProp(glyphNode, "name")) {
          button.setGlyph(*name);
        } else {
          kLog.warn("ui tree: glyph node without a name, node skipped");
        }
        const double* size = numProp(glyphNode, "size");
        button.setGlyphSize(size != nullptr ? static_cast<float>(*size) * ctx.scale : defaultGlyphSize);
        button.glyph()->setRotation(validatedRotationProp(glyphNode).value_or(0.0F));
      } else if (glyphNode.type == "image") {
        // An image replaces the font glyph in the slot, and vice versa, so the
        // slot never shows both at once.
        button.clearGlyph();
        if (const std::string* path = strProp(glyphNode, "path")) {
          const std::string resolved = ctx.resolvePath(*path);
          const double* width = numProp(glyphNode, "width");
          const double* height = numProp(glyphNode, "height");
          button.setGlyphImageSource(
              renderer, resolved, width != nullptr ? static_cast<float>(*width) * ctx.scale : defaultGlyphSize,
              height != nullptr ? static_cast<float>(*height) * ctx.scale : defaultGlyphSize
          );
          button.glyphImage()->setRotation(validatedRotationProp(glyphNode).value_or(0.0F));
        } else {
          kLog.warn("ui tree: image glyph node without a path, node skipped");
          button.clearGlyphImage();
        }
      } else {
        kLog.warn("ui tree: glyph node of type '{}' is not a glyph or image, skipped", glyphNode.type);
        // An invalid occupant clears the slot, so the previous glyph or image
        // does not survive the re-render.
        button.clearGlyph();
        button.clearGlyphImage();
      }
    }

    class ButtonBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer& renderer) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* button = static_cast<Button*>(&node);
        const std::string* text = strProp(desired, "text");
        const std::string* glyph = strProp(desired, "glyph");
        // `glyph` also accepts a ui.glyph or ui.image node, so one icon can carry a
        // rotation or a custom image beside the name.
        const UiTreeNode* glyphNode = nodeProp(desired, "glyph");
        const bool hasGlyph = glyph != nullptr || glyphNode != nullptr;
        if (text != nullptr) {
          button->setText(*text);
        } else if (hasGlyph) {
          button->setText("");
        }
        if (desired.props.contains("font") || (text != nullptr && !text->empty())) {
          // Not for a glyph-only button: setFont creates the label, which
          // would flip it to the taller text chrome tier.
          button->setFont(fontProp(desired, ctx.defaultFont, ctx.scale * ctx.fontScale));
        }
        // After setFont, which also resizes an existing font glyph.
        const double* glyphSizeProp = numProp(desired, "glyphSize");
        const float resolvedGlyphSize =
            glyphSizeProp != nullptr ? ctx.scaled(*glyphSizeProp) : Style::fontSizeBody * ctx.scale;
        if (glyph != nullptr) {
          button->clearGlyphImage();
          button->setGlyph(*glyph);
          button->setGlyphSize(resolvedGlyphSize);
          button->glyph()->setRotation(0.0F);
        } else if (glyphNode != nullptr) {
          applyButtonGlyphNode(ctx, *button, *glyphNode, resolvedGlyphSize, renderer);
        }
        if (auto variant = parseButtonVariant(desired)) {
          button->setVariant(*variant);
        }
        if (const std::string* contentAlign = strProp(desired, "contentAlign")) {
          if (*contentAlign == "start") {
            button->setContentAlign(ButtonContentAlign::Start);
          } else if (*contentAlign == "end") {
            button->setContentAlign(ButtonContentAlign::End);
          } else if (*contentAlign == "center") {
            button->setContentAlign(ButtonContentAlign::Center);
          } else {
            kLog.warn("ui tree: unknown button contentAlign '{}'", *contentAlign);
          }
        }
        if (const bool* enabled = boolProp(desired, "enabled")) {
          button->setEnabled(*enabled);
        }
        if (const bool* selected = boolProp(desired, "selected")) {
          button->setSelected(*selected);
        }
        // Unconditional: a tooltip dropped between renders must clear on the
        // retained Button. An empty text routes to InputArea::clearTooltip().
        const std::string* tooltip = strProp(desired, "tooltip");
        button->setTooltip(tooltip != nullptr ? *tooltip : "");
        // Like the wrapper controls, hover handlers clear on removal instead of
        // being retained: a stale one keeps firing and keeps the Button's
        // InputArea enabled for a callback the tree no longer declares.
        if (const std::string* onHover = callbackProp(desired, "onHover"); onHover != nullptr) {
          if (*onHover != m_onHover) {
            ctx.events.releaseHover(&node);
            m_onHover = *onHover;
            button->setOnEnter([&events = ctx.events, name = m_onHover, key = desired.key, node = &node] {
              events.openHover(name, key, node);
            });
            button->setOnLeave([&events = ctx.events, node = &node] { events.releaseHover(node); });
          }
        } else if (!m_onHover.empty()) {
          ctx.events.releaseHover(&node);
          m_onHover.clear();
          button->setOnEnter(nullptr);
          button->setOnLeave(nullptr);
        }
        if (const std::string* onClick = strProp(desired, "onClick"); onClick != nullptr && *onClick != m_onClick) {
          m_onClick = *onClick;
          button->setOnClick([&events = ctx.events, name = m_onClick] { events.emit(ControlCallback{name}); });
        }
        if (const std::string* onRightClick = strProp(desired, "onRightClick");
            onRightClick != nullptr && *onRightClick != m_onRightClick) {
          m_onRightClick = *onRightClick;
          button->setOnRightClickWithPointer([&events = ctx.events, name = m_onRightClick](
                                                 float x, float y, std::uint32_t serial, std::uint32_t time
                                             ) {
            ControlCallback callback{name};
            callback.pointerContext = ControlCallback::PointerContext{.x = x, .y = y, .serial = serial, .time = time};
            events.emit(callback);
          });
        }
        // Compact hosts (bar widgets): drop the settings-tier control chrome
        // (min-height, wide padding) and hug the content: a bar capsule is
        // barely one control height tall. Applied after setText/setGlyph, whose
        // label creation re-applies the text-tier chrome. Explicit width/height
        // below still override.
        if (ctx.compactControls) {
          button->setMinHeight(0.0F);
          button->setPadding(Style::spaceXs * ctx.scale);
        }
        if (auto size = parseControlSize(desired)) {
          button->setControlHeight(ctx.scaled(*size));
        }
        if (width != nullptr) {
          button->setMinWidth(ctx.scaled(*width));
          button->setMaxWidth(ctx.scaled(*width));
        }
        if (height != nullptr) {
          button->setMinHeight(ctx.scaled(*height));
          button->setMaxHeight(ctx.scaled(*height));
        }
      }

    private:
      std::string m_onClick; // last-wired targets
      std::string m_onRightClick;
      std::string m_onHover;
    };

    class ToggleBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        auto* toggle = static_cast<Toggle*>(&node);
        if (const bool* checked = boolProp(desired, "checked")) {
          const double v = *checked ? 1.0 : 0.0;
          if (!m_checked.has_value() || *m_checked != v) {
            m_checked = v;
            toggle->setChecked(*checked);
          }
        }
        if (const bool* enabled = boolProp(desired, "enabled")) {
          toggle->setEnabled(*enabled);
        }
        if (const std::string* onChange = strProp(desired, "onChange");
            onChange != nullptr && *onChange != m_onChange) {
          m_onChange = *onChange;
          toggle->setOnChange([&events = ctx.events, name = m_onChange](bool value) {
            events.emit(ControlCallback{name, value ? "true" : "false"});
          });
        }
      }

    private:
      // Applied only when the declared value differs from the last applied one, so an
      // async re-render never fights an optimistic local change.
      std::optional<double> m_checked;
      std::string m_onChange; // last-wired target
    };

    class SliderBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        auto* slider = static_cast<Slider*>(&node);
        // Only the user's changes are reported, not the ones this render makes.
        slider->setOnValueChanged(nullptr);
        const double* minV = numProp(desired, "min");
        const double* maxV = numProp(desired, "max");
        if (minV != nullptr || maxV != nullptr) {
          slider->setRange(minV != nullptr ? *minV : slider->minValue(), maxV != nullptr ? *maxV : slider->maxValue());
        }
        if (const double* step = numProp(desired, "step")) {
          slider->setStep(*step);
        }
        // Don't fight an in-progress drag, and only re-apply a changed value.
        if (const double* value = numProp(desired, "value");
            value && !slider->dragging() && (!m_value.has_value() || *m_value != *value)) {
          m_value = *value;
          slider->setValue(*value);
        }

        if (const bool* enabled = boolProp(desired, "enabled")) {
          slider->setEnabled(*enabled);
        }
        if (const std::string* onChange = strProp(desired, "onChange")) {
          m_onChange = *onChange;
        }
        if (!m_onChange.empty()) {
          slider->setOnValueChanged([&events = ctx.events, name = m_onChange](double value) {
            events.emit(ControlCallback{name, std::format("{}", value), "", true});
          });
        }
        if (const std::string* onDragEnd = strProp(desired, "onDragEnd");
            onDragEnd != nullptr && *onDragEnd != m_onDragEnd) {
          m_onDragEnd = *onDragEnd;
          slider->setOnDragEnd([&events = ctx.events, name = m_onDragEnd] { events.emit(ControlCallback{name}); });
        }
        if (auto size = parseControlSize(desired)) {
          slider->setControlHeight(ctx.scaled(*size));
        }
      }

    private:
      // Applied only when the declared value differs from the last applied one, so an
      // async re-render never fights an optimistic local change.
      std::optional<double> m_value;
      std::string m_onChange; // last-wired targets
      std::string m_onDragEnd;
    };

    class SelectBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* select = static_cast<Select*>(&node);
        const std::string* onChangeProp = strProp(desired, "onChange");
        if (const std::vector<std::string>* options = strArrayProp(desired, "options")) {
          select->setOptions(*options);
          m_selectedIndex.reset(); // re-apply the selection against the new option set
        }
        if (const double* index = numProp(desired, "selectedIndex");
            index && (!m_selectedIndex.has_value() || *m_selectedIndex != *index)) {
          m_selectedIndex = *index;
          select->setSelectedIndexSilently(static_cast<std::size_t>(std::max(0.0, *index)));
        }

        if (const bool* enabled = boolProp(desired, "enabled")) {
          select->setEnabled(*enabled);
        }
        if (const std::string* placeholder = strProp(desired, "placeholder")) {
          select->setPlaceholder(*placeholder);
        }
        select->setFontSize(Style::fontSizeBody * ctx.scale * ctx.fontScale);
        if (onChangeProp != nullptr && *onChangeProp != m_onChange) {
          m_onChange = *onChangeProp;
          select->setOnSelectionChanged([&events = ctx.events,
                                         name = m_onChange](std::size_t idx, std::string_view text) {
            events.emit(ControlCallback{name, std::format("{}", idx), std::string(text)});
          });
        }
        if (width != nullptr) {
          const float w = ctx.scaled(*width);
          select->setMinWidth(w);
          if (const double* grow = numProp(desired, "flexGrow"); grow == nullptr || *grow <= 0.0) {
            select->setMaxWidth(w);
          }
        }
        if (auto size = parseControlSize(desired)) {
          select->setControlHeight(ctx.scaled(*size));
        }
        if (height != nullptr) {
          select->setControlHeight(ctx.scaled(*height));
        }
      }

    private:
      // Applied only when the declared value differs from the last applied one, so an
      // async re-render never fights an optimistic local change.
      std::optional<double> m_selectedIndex;
      std::string m_onChange; // last-wired target
    };

    class SegmentedBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer& renderer) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* segmented = static_cast<Segmented*>(&node);
        // Scale before options: buttons pick up their metrics at creation, and
        // effectiveFontSize applies ctx.scale itself, so the font is unscaled here
        // (a pre-scaled font would double-scale) and the chrome follows the
        // surface scale like every other native segmented control.
        segmented->setScale(ctx.scale);
        segmented->setFontSize(Style::fontSizeBody * ctx.fontScale);
        if (ctx.compactControls) {
          segmented->setCompact(true);
        }
        // Options are identity: a changed set rebuilds the segments and forgets
        // the selection, which is then re-applied below against the new set.
        if (const std::vector<UiOption>* options = optionProp(desired, "options"); options && *options != m_options) {
          m_options = *options;
          m_selectedIndex.reset();
          m_onChange.clear();              // the change handler captures the option values
          segmented->setOnChange(nullptr); // drop the stale handler if onChange is absent
          segmented->clearOptions();
          for (std::size_t i = 0; i < options->size(); ++i) {
            const UiOption& option = (*options)[i];
            if (option.glyphNode.has_value()) {
              segmented->addOption(option.label); // the glyph slot is filled below
            } else {
              segmented->addOption(option.label, option.glyph);
            }
            segmented->setOptionTooltip(i, option.tooltip);
          }
        }
        // Object-form glyphs take the segment's glyph slot like a ui.button's.
        // Reapplied every render: setScale/setFontSize above reset glyph sizes.
        for (std::size_t i = 0; i < m_options.size(); ++i) {
          const UiOption& option = m_options[i];
          Button* segment = segmented->segmentButton(i);
          if (option.glyphNode.has_value() && segment != nullptr) {
            applyButtonGlyphNode(ctx, *segment, *option.glyphNode, segmented->glyphSize(), renderer);
          }
        }
        // Like a select's selectedIndex: applied only when it changed, and
        // silently, so a render never fires the callback for its own value.
        if (const double* index = numProp(desired, "selectedIndex");
            index && std::isfinite(*index) && (!m_selectedIndex.has_value() || *m_selectedIndex != *index)) {
          m_selectedIndex = *index;
          segmented->setSelectedIndexSilently(static_cast<std::size_t>(std::max(0.0, *index)));
        }
        if (const bool* enabled = boolProp(desired, "enabled")) {
          segmented->setEnabled(*enabled);
        }
        // setEnabled re-dims the whole control and would clobber the opacity the
        // common props pass applied above; an explicit opacity wins over the dim.
        if (const double* opacity = numProp(desired, "opacity")) {
          segmented->setOpacity(std::clamp(static_cast<float>(*opacity), 0.0F, 1.0F));
        }
        const std::string* onChange = strProp(desired, "onChange");
        const std::string changeName = onChange != nullptr ? *onChange : std::string{};
        if (changeName != m_onChange) {
          m_onChange = changeName;
          segmented->setOnChange(
              changeName.empty() ? std::function<void(std::size_t)>{}
                                 : [&events = ctx.events, changeName, options = m_options](std::size_t index) {
                                     const std::string value =
                                         index < options.size() ? options[index].value : std::string{};
                                     events.emit(ControlCallback{changeName, std::format("{}", index), value});
                                   }
          );
        }
        if (width != nullptr) {
          const float w = ctx.scaled(*width);
          segmented->setMinWidth(w);
          if (const double* grow = numProp(desired, "flexGrow"); grow == nullptr || *grow <= 0.0) {
            segmented->setMaxWidth(w);
          }
        }
        if (height != nullptr) {
          segmented->setMinHeight(ctx.scaled(*height));
          segmented->setMaxHeight(ctx.scaled(*height));
        }
      }

    private:
      std::vector<UiOption> m_options; // last applied
      // Applied only when the declared value differs from the last applied one, so an
      // async re-render never fights an optimistic local change.
      std::optional<double> m_selectedIndex;
      std::string m_onChange; // last-wired target
    };

    class InputBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* input = static_cast<Input*>(&node);
        // Uncontrolled: the host owns the text buffer/cursor. `value` seeds the
        // field once at creation; later reconciles never overwrite what the user
        // typed (the node key keeps the same Input instance alive across renders).
        if (!m_seeded) {
          if (const std::string* value = strProp(desired, "value")) {
            input->setValue(*value);
          }
          // `selectAll` selects the seeded text once, at creation, so the first
          // keystroke replaces it (a rename dialog) instead of appending.
          if (const bool* selectAll = boolProp(desired, "selectAll"); selectAll != nullptr && *selectAll) {
            input->selectAll();
          }
          // `focus` requests keyboard focus once, when the control is created
          // (a fresh key makes a new control), never on later re-renders.
          if (const bool* focus = boolProp(desired, "focus"); focus != nullptr && *focus && ctx.requestFocus) {
            ctx.requestFocus(input->inputArea());
          }
          m_seeded = true;
        }
        if (const std::string* placeholder = strProp(desired, "placeholder")) {
          input->setPlaceholder(*placeholder);
        }
        input->setFont(fontProp(desired, ctx.defaultFont, ctx.scale * ctx.fontScale));
        // Multiline before password: they are mutually exclusive and multiline wins.
        if (const bool* multiline = boolProp(desired, "multiline")) {
          input->setMultiline(*multiline);
        }
        if (const bool* submitOnEnter = boolProp(desired, "submitOnEnter")) {
          input->setSubmitOnEnter(*submitOnEnter);
        }
        if (const bool* password = boolProp(desired, "password")) {
          input->setPasswordMode(*password);
        }
        if (const bool* enabled = boolProp(desired, "enabled")) {
          input->setEnabled(*enabled);
        }
        if (const bool* frameVisible = boolProp(desired, "frameVisible")) {
          input->setFrameVisible(*frameVisible);
        } else {
          input->setFrameVisible(true);
        }
        if (const std::string* onChange = strProp(desired, "onChange");
            onChange != nullptr && *onChange != m_onChange) {
          m_onChange = *onChange;
          input->setOnChange([&events = ctx.events, name = m_onChange](const std::string& value) {
            events.emit(ControlCallback{name, value, "", true});
          });
        }
        if (const std::string* onSubmit = strProp(desired, "onSubmit");
            onSubmit != nullptr && *onSubmit != m_onSubmit) {
          m_onSubmit = *onSubmit;
          input->setOnSubmit([&events = ctx.events, name = m_onSubmit](const std::string& value) {
            events.emit(ControlCallback{name, value});
          });
        }
        if (width != nullptr) {
          input->setMinLayoutWidth(ctx.scaled(*width));
        }
        if (auto size = parseControlSize(desired)) {
          input->setControlHeight(ctx.scaled(*size));
        }
        if (height != nullptr) {
          input->setControlHeight(ctx.scaled(*height));
        }
      }

    private:
      bool m_seeded = false;  // the initial value has been applied
      std::string m_onChange; // last-wired targets
      std::string m_onSubmit;
    };

    class ColorPickerBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        auto& picker = static_cast<ColorPicker&>(node);
        constexpr std::size_t kMaxSwatches = 16;
        picker.setScale(ctx.scale);
        if (const double* width = numProp(desired, "width")) {
          picker.setPickerWidth(static_cast<float>(*width) * ctx.scale);
        } else {
          picker.setFillWidth();
        }

        const bool* alpha = boolProp(desired, "alpha");
        const bool withAlpha = alpha != nullptr && *alpha;
        picker.setAlphaEnabled(withAlpha);

        ColorPicker::Inputs inputs = ColorPicker::Inputs::Full;
        if (const std::string* mode = strProp(desired, "inputs")) {
          if (*mode == "hex") {
            inputs = ColorPicker::Inputs::Hex;
          } else if (*mode == "none") {
            inputs = ColorPicker::Inputs::None;
          } else if (*mode != "full") {
            kLog.warn("ui tree: colorPicker has unknown inputs '{}'", *mode);
          }
        }
        picker.setInputs(inputs);

        std::vector<Color> swatches;
        if (const std::vector<std::string>* entries = strArrayProp(desired, "swatches")) {
          for (const std::string& entry : *entries) {
            if (swatches.size() == kMaxSwatches) {
              kLog.warn("ui tree: colorPicker keeps the first {} swatches", kMaxSwatches);
              break;
            }
            Color color{};
            if (tryParseHexColor(entry, color)) {
              swatches.push_back(color);
            } else {
              kLog.warn("ui tree: colorPicker skips invalid swatch '{}'", entry);
            }
          }
        }
        picker.setSwatches(std::move(swatches));

        // Reads the picker's current alpha mode, so callbacks wired earlier stay correct when it changes.
        const auto format = [owner = &picker](const Color& color) {
          return owner->alphaEnabled() ? formatRgbaHex(color) : formatRgbHex(color);
        };
        // Like a slider's value: applied only when the prop itself changes, so re-applying an
        // unchanged tree never undoes the user's edits, and never mid-drag.
        if (const std::string* value = strProp(desired, "value"); value != nullptr && !picker.dragging()) {
          Color color{};
          if (*value == m_value) {
            // Unchanged since the last render.
          } else if (!tryParseHexColor(*value, color)) {
            kLog.warn("ui tree: colorPicker has invalid value '{}'", *value);
            m_value = *value;
          } else {
            m_value = *value;
            if (!withAlpha) {
              color.a = 1.0F;
            }
            // Echoing onChange back is a no-op, so it never rewrites the field being typed in.
            if (format(color) != format(picker.color())) {
              picker.setColor(color);
            }
          }
        }
        if (const bool* enabled = boolProp(desired, "enabled")) {
          picker.setEnabled(*enabled);
        }

        const std::string* onChange = callbackProp(desired, "onChange");
        const std::string changeName = onChange != nullptr ? *onChange : std::string{};
        if (changeName != m_onChange) {
          m_onChange = changeName;
          picker.setOnColorChanged(
              changeName.empty() ? std::function<void(const Color&)>{}
                                 : [&events = ctx.events, changeName, format](const Color& color) {
                                     events.emit(ControlCallback{changeName, format(color), "", true});
                                   }
          );
        }
        const std::string* onChangeEnd = callbackProp(desired, "onChangeEnd");
        const std::string endName = onChangeEnd != nullptr ? *onChangeEnd : std::string{};
        if (endName != m_onChangeEnd) {
          m_onChangeEnd = endName;
          picker.setOnColorCommitted(
              endName.empty() ? std::function<void(const Color&)>{}
                              : [&events = ctx.events, endName, format](const Color& color) {
                                  events.emit(ControlCallback{endName, format(color)});
                                }
          );
        }
      }

    private:
      std::string m_value;    // last-applied value prop
      std::string m_onChange; // last-wired targets
      std::string m_onChangeEnd;
    };

  } // namespace

  std::span<const ControlType> inputControls() {
    static const std::array kTypes = {
        ControlType{
            .name = "button",
            .props =
                {"height", "text", "glyph", "font", "glyphSize", "variant", "contentAlign", "enabled", "selected",
                 "onClick", "onRightClick", "tooltip", "controlSize", "onHover"},
            .create = createDefault<Button>,
            .binding = ButtonBinding{},
        },
        ControlType{
            .name = "toggle",
            .props = {"height", "checked", "enabled", "onChange"},
            .create = createDefault<Toggle>,
            .binding = ToggleBinding{},
        },
        ControlType{
            .name = "slider",
            .props = {"height", "min", "max", "step", "value", "enabled", "onChange", "onDragEnd", "controlSize"},
            .create = createDefault<Slider>,
            .binding = SliderBinding{},
        },
        ControlType{
            .name = "select",
            .props = {"height", "options", "selectedIndex", "enabled", "placeholder", "onChange", "controlSize"},
            .create = createDefault<Select>,
            .binding = SelectBinding{},
        },
        ControlType{
            .name = "segmented",
            .props = {"height", "options", "selectedIndex", "enabled", "onChange"},
            .create = createDefault<Segmented>,
            .binding = SegmentedBinding{},
        },
        ControlType{
            .name = "input",
            .props =
                {"height", "value", "placeholder", "font", "enabled", "password", "multiline", "focus", "onChange",
                 "onSubmit", "controlSize", "submitOnEnter", "frameVisible", "selectAll"},
            .create = createDefault<Input>,
            .binding = InputBinding{},
        },
        ControlType{
            .name = "color_picker",
            .props = {"value", "alpha", "inputs", "swatches", "enabled", "onChange", "onChangeEnd"},
            .create = createDefault<ColorPicker>,
            .binding = ColorPickerBinding{},
        },
    };
    return kTypes;
  }

} // namespace ui
