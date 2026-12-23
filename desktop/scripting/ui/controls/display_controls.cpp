#include "core/log.h"
#include "render/core/renderer.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/controls/control_context.h"
#include "scripting/ui/controls/control_type.h"
#include "scripting/ui/ui_tree.h"
#include "scripting/ui/ui_tree_props.h"
#include "shell/controls/markdown_view.h"
#include "shell/visuals/graph.h"
#include "ui/controls/box.h"
#include "ui/controls/fill_label.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/controls/label.h"
#include "ui/controls/progress_bar.h"
#include "ui/controls/ring.h"
#include "ui/controls/separator.h"
#include "ui/controls/spacer.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ui {
  namespace {

    constexpr Logger kLog("ui-tree");

    std::optional<TextAlign> parseTextAlign(const UiTreeNode& node) {
      const std::string* token = strProp(node, "textAlign");
      if (token == nullptr) {
        return std::nullopt;
      }
      if (*token == "start") {
        return TextAlign::Start;
      }
      if (*token == "center") {
        return TextAlign::Center;
      }
      if (*token == "end") {
        return TextAlign::End;
      }
      kLog.warn("ui node '{}': unknown textAlign '{}'", node.type, *token);
      return std::nullopt;
    }

    std::vector<float> toFloatSeries(const std::vector<double>& values) {
      std::vector<float> out;
      out.reserve(values.size());
      for (double v : values) {
        out.push_back(std::clamp(static_cast<float>(v), 0.0F, 1.0F));
      }
      return out;
    }

    // ui.fillLabel `fillRanges`: a flat {first1, last1, first2, last2, ...} array of 1-based inclusive
    // byte indices (string.find results) mapped to 0-based [start, end) ranges. A malformed pair
    // becomes an empty range that FillLabel skips, so later pairs keep their segment index.
    std::vector<FillRange> parseFillRanges(const std::vector<double>& values) {
      constexpr auto kMaxByteIndex = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
      std::vector<FillRange> out;
      out.reserve(values.size() / 2);
      for (std::size_t i = 0; i + 1 < values.size(); i += 2) {
        const double first = values[i];
        const double last = values[i + 1];
        const bool valid = first >= 1.0
            && last >= first
            && last <= kMaxByteIndex
            && std::floor(first) == first
            && std::floor(last) == last;
        out.push_back(
            valid
                ? FillRange{.startByte = static_cast<std::size_t>(first) - 1, .endByte = static_cast<std::size_t>(last)}
                : FillRange{}
        );
      }
      return out;
    }

    // Text props shared by ui.label and ui.fillLabel (everything but maxLines).
    void applyLabelProps(const ControlContext& ctx, Label& label, const UiTreeNode& desired) {
      label.setFont(fontProp(desired, ctx.defaultFont, ctx.scale * ctx.fontScale));
      LabelBaselineMode baselineMode = LabelBaselineMode::Text;
      if (const std::string* baseline = strProp(desired, "baseline")) {
        if (auto mode = labelBaselineModeFromToken(*baseline)) {
          baselineMode = *mode;
        } else {
          kLog.warn("ui node '{}': unknown baseline '{}'", desired.type, *baseline);
        }
      }
      label.setBaselineMode(baselineMode);
      if (const std::string* text = strProp(desired, "text")) {
        label.setText(*text);
      }
      if (auto color = parseColor(desired, "color")) {
        label.setColor(*color);
      } else {
        label.setColor(ctx.defaultLabelColor);
      }
      if (const double* maxWidth = numProp(desired, "maxWidth")) {
        label.setMaxWidth(static_cast<float>(*maxWidth) * ctx.scale);
      }
      if (auto align = parseTextAlign(desired)) {
        label.setTextAlign(*align);
      }
      const bool* shadow = boolProp(desired, "shadow");
      if (shadow == nullptr) {
        warnMistypedOptionalProp(desired, "shadow", "a boolean");
      }
      if (shadow != nullptr && *shadow) {
        // Same text shadow as the built-in desktop widgets.
        constexpr float kShadowAlpha = 0.3F;
        label.setShadow(
            colorSpecFromRole(ColorRole::Shadow, kShadowAlpha), Style::textShadowOffsetX, Style::textShadowOffsetY
        );
      } else {
        label.clearShadow();
      }
    }

    class BoxBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* box = &controlOf<Box>(node);
        // A dropped style prop resets to the default
        // so a retained box does not keep a removed section's styling.
        if (auto fill = parseColor(desired, "fill")) {
          box->setFill(*fill);
        } else {
          box->clearFill();
        }
        if (const double* radius = numProp(desired, "radius")) {
          box->setRadius(ctx.scaled(*radius));
        } else {
          box->setRadius(0.0F);
        }
        if (auto border = parseColor(desired, "border")) {
          const double* borderWidth = numProp(desired, "borderWidth");
          box->setBorder(*border, borderWidth != nullptr ? ctx.scaled(*borderWidth) : 1.0F);
        } else {
          box->clearBorder();
        }
        if (const double* softness = numProp(desired, "softness")) {
          box->setSoftness(static_cast<float>(*softness));
        } else {
          box->setSoftness(1.0F);
        }
        const float boxWidth = width != nullptr ? ctx.scaled(*width) : node.width();
        const float boxHeight = height != nullptr ? ctx.scaled(*height) : node.height();
        box->setSize(boxWidth, boxHeight);
        if (auto* inputArea = inputAreaOf(node)) {
          inputArea->setSize(boxWidth, boxHeight);
        }
        m_wrapper.sync(ctx.events, node, desired);
      }

    private:
      ActivationCallbacks m_wrapper;
    };

    void applyLabel(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      auto* label = static_cast<Label*>(&node);
      applyLabelProps(ctx, *label, desired);
      if (const double* maxLines = numProp(desired, "maxLines")) {
        label->setMaxLines(static_cast<int>(*maxLines));
      }
    }

    void applyFillLabel(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      auto* fill = static_cast<FillLabel*>(&node);
      applyLabelProps(ctx, fill->label(), desired);
      if (auto color = parseColor(desired, "fillColor")) {
        fill->setFillColor(*color);
      } else {
        fill->setFillColor(colorSpecFromRole(ColorRole::Primary));
      }
      const std::vector<double>* ranges = arrayProp(desired, "fillRanges");
      if (ranges != nullptr) {
        fill->setFillRanges(parseFillRanges(*ranges));
      } else {
        warnMistypedOptionalProp(desired, "fillRanges", "a flat number array");
        fill->setFillRanges({FillRange{.startByte = 0, .endByte = fill->label().text().size()}});
      }
      const double* progress = numProp(desired, "fillProgress");
      if (progress == nullptr) {
        warnMistypedOptionalProp(desired, "fillProgress", "a number");
      }
      const double value = progress != nullptr && std::isfinite(*progress) ? std::max(0.0, *progress) : 0.0;
      // Clamp before the integer cast: segments past the last range are all already filled.
      const double completed =
          std::min(std::floor(value), static_cast<double>(std::numeric_limits<std::uint32_t>::max()));
      fill->setFillProgress(static_cast<std::size_t>(completed), static_cast<float>(value - std::floor(value)));
    }

    void applyGlyph(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      auto* glyph = static_cast<Glyph*>(&node);
      if (const std::string* name = strProp(desired, "name")) {
        glyph->setGlyph(*name);
      }
      if (const double* size = numProp(desired, "size")) {
        glyph->setGlyphSize(ctx.scaled(*size));
      } else {
        glyph->setGlyphSize(Style::baseGlyphSize * ctx.scale);
      }
      if (auto color = parseColor(desired, "color")) {
        glyph->setColor(*color);
      } else {
        glyph->setColor(ctx.defaultGlyphColor);
      }
    }

    class ImageBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer& renderer) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* image = &controlOf<Image>(node);
        if (const double* radius = numProp(desired, "radius")) {
          image->setRadius(ctx.scaled(*radius));
        }
        if (auto fit = parseImageFit(desired, "image")) {
          image->setFit(*fit);
        }
        if (auto border = parseColor(desired, "border")) {
          const double* borderWidth = numProp(desired, "borderWidth");
          image->setBorder(*border, borderWidth != nullptr ? ctx.scaled(*borderWidth) : Style::borderWidth);
        } else {
          image->setBorder(clearColorSpec(), 0.0F);
        }
        const float imageWidth = width != nullptr ? ctx.scaled(*width) : node.width();
        const float imageHeight = height != nullptr ? ctx.scaled(*height) : imageWidth;
        image->setSize(imageWidth, imageHeight);
        if (auto* inputArea = inputAreaOf(node)) {
          inputArea->setSize(imageWidth, imageHeight);
        }
        if (const std::string* path = strProp(desired, "path")) {
          const std::string resolved = ctx.resolvePath(*path);
          if (resolved != m_path) {
            m_path = resolved;
            image->setAsyncReadyCallback([image, resolved] {
              if (image->loadState() == ImageLoadState::Failed) {
                kLog.warn("ui tree: image failed to load '{}'", resolved);
              }
            });
            const int targetSize = static_cast<int>(std::round(std::max({1.0F, imageWidth, imageHeight})));
            image->setSourceFile(renderer, resolved, {.targetSize = targetSize, .mipmap = true});
          }
        }
        const bool* colorize = boolProp(desired, "colorize");
        if (colorize == nullptr) {
          warnMistypedOptionalProp(desired, "colorize", "a boolean");
        }
        if (colorize != nullptr && *colorize) {
          image->setForegroundTint(ctx.defaultGlyphColor);
        } else {
          image->setForegroundTint(std::nullopt);
        }
        m_wrapper.sync(ctx.events, node, desired);
      }

    private:
      std::string m_path; // last-applied resolved source
      ActivationCallbacks m_wrapper;
    };

    void applySeparator(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      auto* separator = static_cast<Separator*>(&node);
      if (const double* thickness = numProp(desired, "thickness")) {
        separator->setThickness(ctx.scaled(*thickness));
      }
      if (auto color = parseColor(desired, "color")) {
        separator->setColor(*color);
      } else {
        separator->setColor(colorSpecFromRole(ColorRole::OutlineVariant));
      }
      if (const double* spacing = numProp(desired, "spacing")) {
        separator->setSpacing(ctx.scaled(*spacing));
      }
      if (const std::string* orientation = strProp(desired, "orientation")) {
        if (*orientation == "horizontal") {
          separator->setOrientation(SeparatorOrientation::HorizontalRule);
        } else if (*orientation == "vertical") {
          separator->setOrientation(SeparatorOrientation::VerticalRule);
        } else if (*orientation == "auto") {
          separator->setOrientation(SeparatorOrientation::Auto);
        } else {
          kLog.warn("ui tree: separator has unknown orientation '{}'", *orientation);
        }
      }
    }

    void applySpacer(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      const double* width = numProp(desired, "width");
      const double* height = numProp(desired, "height");
      if (width != nullptr || height != nullptr) {
        node.setSize(
            width != nullptr ? ctx.scaled(*width) : node.width(),
            height != nullptr ? ctx.scaled(*height) : node.height()
        );
      }
    }

    void applyProgress(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      const double* width = numProp(desired, "width");
      const double* height = numProp(desired, "height");
      auto* progress = static_cast<ProgressBar*>(&node);
      if (const double* value = numProp(desired, "progress")) {
        progress->setProgress(std::clamp(static_cast<float>(*value), 0.0F, 1.0F));
      }
      if (auto fill = parseColor(desired, "fill")) {
        progress->setFill(*fill);
      } else {
        progress->setFill(colorSpecFromRole(ColorRole::Primary));
      }
      if (auto track = parseColor(desired, "track")) {
        progress->setTrack(*track);
      } else {
        progress->setTrack(colorSpecFromRole(ColorRole::SurfaceContainer));
      }
      if (const double* radius = numProp(desired, "radius")) {
        progress->setRadius(ctx.scaled(*radius));
      } else {
        progress->setRadius(Style::scaledRadiusSm());
      }
      // An absent marker clears the line, so a tree can drop it without restructuring.
      if (const double* marker = numProp(desired, "marker")) {
        progress->setMarkerWidth(Style::progressMarkerWidth * ctx.scale);
        progress->setMarker(static_cast<float>(*marker));
      } else {
        progress->clearMarker();
      }
      if (auto markerColor = parseColor(desired, "markerColor")) {
        progress->setMarkerColor(*markerColor);
      }
      progress->setSize(
          width != nullptr ? ctx.scaled(*width) : node.width(), height != nullptr ? ctx.scaled(*height) : node.height()
      );
    }

    // Every ring prop is declarative: an absent key returns to its default, so a retained ring
    // matches a freshly built one with the same props.
    void applyRing(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
      const double* width = numProp(desired, "width");
      const double* height = numProp(desired, "height");
      auto* ring = static_cast<Ring*>(&node);
      const double* value = numProp(desired, "progress");
      ring->setProgress(value != nullptr ? static_cast<float>(*value) : 0.0F);
      const auto fill = parseColor(desired, "fill");
      ring->setFill(fill.value_or(Ring::kDefaultFill));
      const auto track = parseColor(desired, "track");
      ring->setTrack(track.value_or(Ring::kDefaultTrack));
      const double* thickness = numProp(desired, "thickness");
      ring->setThickness(thickness != nullptr ? ctx.scaled(*thickness) : Ring::kDefaultThickness * ctx.scale);
      ring->setSize(
          width != nullptr ? ctx.scaled(*width) : node.width(), height != nullptr ? ctx.scaled(*height) : node.height()
      );
    }

    class GraphBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* graph = &controlOf<Graph>(node);
        if (const std::vector<double>* values = arrayProp(desired, "values")) {
          graph->setValues(toFloatSeries(*values));
        }
        if (const std::vector<double>* values2 = arrayProp(desired, "values2")) {
          graph->setValues2(toFloatSeries(*values2));
        }
        if (auto color = parseColor(desired, "color")) {
          graph->setColor(*color);
        } else {
          graph->setColor(colorSpecFromRole(ColorRole::Primary));
        }
        if (auto color2 = parseColor(desired, "color2")) {
          graph->setColor2(*color2);
        } else {
          graph->setColor2(colorSpecFromRole(ColorRole::Secondary));
        }
        if (const double* lineWidth = numProp(desired, "lineWidth")) {
          graph->setLineWidth(ctx.scaled(*lineWidth));
        }
        if (const double* fillOpacity = numProp(desired, "fillOpacity")) {
          graph->setFillOpacity(std::clamp(static_cast<float>(*fillOpacity), 0.0F, 1.0F));
        }
        const float graphWidth = width != nullptr ? ctx.scaled(*width) : graph->width();
        const float graphHeight = height != nullptr ? ctx.scaled(*height) : graph->height();
        graph->setSize(graphWidth, graphHeight);
        InputArea* inputArea = inputAreaOf(node);
        if (inputArea != nullptr) {
          inputArea->setSize(graphWidth, graphHeight);
        }
        syncPointerCallbacks(ctx.events, node, desired);
      }

    private:
      // Both edges of a graph's pointer session are wired together: the enter/motion
      // reporter and the leave share one coalescing stream key, so the script queue
      // holds a single pending event per graph and the newest one always wins. A
      // fresh key per rewire keeps a superseded stream from swallowing the leave the
      // old wiring owes.
      void syncPointerCallbacks(ControlEvents& events, Node& node, const UiTreeNode& desired) {
        const std::string* move = callbackProp(desired, "onPointerMove");
        const std::string* leave = callbackProp(desired, "onPointerLeave");
        const std::string moveName = move != nullptr ? *move : std::string{};
        const std::string leaveName = leave != nullptr ? *leave : std::string{};
        if (moveName == m_onPointerMove && leaveName == m_onPointerLeave) {
          return;
        }
        events.releasePointer(&node);
        m_onPointerMove = moveName;
        m_onPointerLeave = leaveName;

        InputArea* inputArea = inputAreaOf(node);
        if (inputArea == nullptr) {
          return; // no wrapper: inputWrapperMismatch rebuilds instead of rewiring
        }
        if (moveName.empty() && leaveName.empty()) {
          inputArea->setOnEnter(nullptr);
          inputArea->setOnMotion(nullptr);
          inputArea->setOnLeave(nullptr);
          return;
        }
        const std::string streamKey = events.nextStreamKey("graph-pointer");

        // Position is normalized to [0,1] over the graph's content area, which fills
        // the whole control (Graph::setSize puts the render node at 0,0, no inset).
        auto report = [&events, name = moveName, key = streamKey, inputArea](const InputArea::PointerData& pointer) {
          if (name.empty() || inputArea->width() <= 0.0F || inputArea->height() <= 0.0F) {
            return;
          }
          const float normX = std::clamp(pointer.localX / inputArea->width(), 0.0F, 1.0F);
          const float normY = std::clamp(pointer.localY / inputArea->height(), 0.0F, 1.0F);
          events.emit(ControlCallback{name, std::format("{:.4F}", normX), std::format("{:.4F}", normY), true, key});
        };
        inputArea->setOnEnter([&events, node = &node, leaveName, key = streamKey,
                               report](const InputArea::PointerData& pointer) {
          events.openPointer(node, leaveName, key);
          report(pointer);
        });
        inputArea->setOnMotion(report);
        inputArea->setOnLeave([&events, node = &node] { events.releasePointer(node); });
      }

      std::string m_onPointerMove; // last-wired targets
      std::string m_onPointerLeave;
    };

    class MarkdownBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* md = static_cast<MarkdownView*>(&node);
        // The scale check sits outside the text-presence gate: a render that
        // omits text (retained-prop convention) must still pick up a rescale.
        const std::string* text = strProp(desired, "text");
        if ((text != nullptr && *text != m_text) || ctx.scale != m_scale || ctx.fontScale != m_fontScale) {
          if (text != nullptr) {
            m_text = *text;
          }
          m_scale = ctx.scale;
          m_fontScale = ctx.fontScale;
          md->setMarkdown(m_text, ctx.scale, ctx.fontScale);
        }
        if (width != nullptr) {
          md->setMinWidth(ctx.scaled(*width));
          md->setMaxWidth(ctx.scaled(*width));
        }
        if (height != nullptr) {
          md->setMinHeight(ctx.scaled(*height));
          md->setMaxHeight(ctx.scaled(*height));
        }
      }

    private:
      std::string m_text;       // source cache - setMarkdown re-parses, only call on change
      float m_scale = 0.0F;     // content scale baked into the parsed markdown
      float m_fontScale = 0.0F; // text-only multiplier baked into the parsed markdown
    };

  } // namespace

  std::span<const ControlType> displayControls() {
    static const std::array kTypes = {
        ControlType{
            .name = "box",
            .props = {"height", "fill", "radius", "border", "borderWidth", "softness", "onClick", "onHover", "tooltip"},
            .create = createDefault<Box>,
            .binding = BoxBinding{},
            .wrapper = InputWrapper::Activation,
        },
        ControlType{
            .name = "label",
            .props = {"height", "text", "font", "color", "maxWidth", "maxLines", "textAlign", "baseline", "shadow"},
            .create = createDefault<Label>,
            .binding = applyLabel,
        },
        ControlType{
            .name = "fill_label",
            .props =
                {"height", "text", "font", "color", "maxWidth", "textAlign", "baseline", "shadow", "fillColor",
                 "fillRanges", "fillProgress"},
            .create = createDefault<FillLabel>,
            .binding = applyFillLabel,
        },
        ControlType{
            .name = "glyph",
            .props = {"height", "name", "size", "color"},
            .create = createDefault<Glyph>,
            .binding = applyGlyph,
        },
        ControlType{
            .name = "image",
            .props =
                {"height", "path", "radius", "fit", "border", "borderWidth", "colorize", "onClick", "onHover",
                 "tooltip"},
            .create = createDefault<Image>,
            .binding = ImageBinding{},
            .wrapper = InputWrapper::Activation,
        },
        ControlType{
            .name = "separator",
            .props = {"height", "thickness", "color", "spacing", "orientation"},
            .create = createDefault<Separator>,
            .binding = applySeparator,
        },
        ControlType{
            .name = "spacer",
            .props = {"height"},
            .create = createDefault<Spacer>,
            .binding = applySpacer,
        },
        ControlType{
            .name = "progress",
            .props = {"height", "progress", "fill", "track", "radius", "marker", "markerColor"},
            .create = createDefault<ProgressBar>,
            .binding = applyProgress,
        },
        ControlType{
            .name = "ring",
            .props = {"height", "progress", "fill", "track", "thickness"},
            .create = createDefault<Ring>,
            .binding = applyRing,
        },
        ControlType{
            .name = "graph",
            .props =
                {"height", "values", "values2", "color", "color2", "lineWidth", "fillOpacity", "onPointerMove",
                 "onPointerLeave"},
            .create = createDefault<Graph>,
            .binding = GraphBinding{},
            .wrapper = InputWrapper::PointerTracking,
        },
        ControlType{
            .name = "markdown",
            .props = {"height", "text"},
            .create = createDefault<MarkdownView>,
            .binding = MarkdownBinding{},
        },
    };
    return kTypes;
  }

} // namespace ui
