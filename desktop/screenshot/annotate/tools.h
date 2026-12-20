#pragma once

#include "screenshot/annotate/annotation_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

// The annotation editor's tool vocabulary, shared by the overlay and its panels.
namespace screenshot::annotate {

  enum class AnnotationTool : std::uint8_t {
    Move,
    Brush,
    Highlighter,
    Line,
    Arrow,
    Rectangle,
    Circle,
    Text,
    Numbering,
    Blur,
    Eraser,
    Crop,
  };

  // One row per tool, in enum order: everything the editor, toolbar, keymap and state file know about it.
  struct AnnotationToolInfo {
    AnnotationTool tool;
    // The tool's key in the remembered state file.
    std::string_view name;
    double defaultWidth = 6.0;
    // Move and Crop carry no stroke; Eraser and Blur take a size but no color.
    bool usesSize = true;
    bool usesColor = true;
    // Works on a captured background, which Live mode does not have.
    bool needsBackground = false;
    // Shapes are two-point drags: {start, end}.
    bool shape = false;
    bool freehand = false;
    const char* glyph;
    const char* tooltipKey;
    // Plain-key shortcut, lower case; the upper case letter picks it too.
    char key;
  };

  inline constexpr std::array kAnnotationTools = {
      AnnotationToolInfo{
          .tool = AnnotationTool::Move,
          .name = "move",
          .usesSize = false,
          .usesColor = false,
          .glyph = "arrows-move",
          .tooltipKey = "bar.annotate.tool-move",
          .key = 'm'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Brush,
          .name = "brush",
          .freehand = true,
          .glyph = "brush",
          .tooltipKey = "bar.annotate.tool-brush",
          .key = 'b'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Highlighter,
          .name = "highlighter",
          .defaultWidth = 24.0,
          .freehand = true,
          .glyph = "highlight",
          .tooltipKey = "bar.annotate.tool-highlighter",
          .key = 'h'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Line,
          .name = "line",
          .shape = true,
          .glyph = "line",
          .tooltipKey = "bar.annotate.tool-line",
          .key = 'l'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Arrow,
          .name = "arrow",
          .shape = true,
          .glyph = "arrow-up-right",
          .tooltipKey = "bar.annotate.tool-arrow",
          .key = 'a'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Rectangle,
          .name = "rectangle",
          .shape = true,
          .glyph = "square",
          .tooltipKey = "bar.annotate.tool-rectangle",
          .key = 's'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Circle,
          .name = "circle",
          .shape = true,
          .glyph = "circle",
          .tooltipKey = "bar.annotate.tool-circle",
          .key = 'o'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Text,
          .name = "text",
          .defaultWidth = 24.0,
          .glyph = "typography",
          .tooltipKey = "bar.annotate.tool-text",
          .key = 't'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Numbering,
          .name = "numbering",
          .defaultWidth = 32.0,
          .glyph = "number",
          .tooltipKey = "bar.annotate.tool-numbering",
          .key = 'n'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Blur,
          .name = "blur",
          .defaultWidth = 32.0,
          .usesColor = false,
          .needsBackground = true,
          .shape = true,
          .glyph = "blur",
          .tooltipKey = "bar.annotate.tool-blur",
          .key = 'u'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Eraser,
          .name = "eraser",
          .defaultWidth = 28.0,
          .usesColor = false,
          .glyph = "eraser",
          .tooltipKey = "bar.annotate.tool-eraser",
          .key = 'e'
      },
      AnnotationToolInfo{
          .tool = AnnotationTool::Crop,
          .name = "crop",
          .usesSize = false,
          .usesColor = false,
          .needsBackground = true,
          .glyph = "crop",
          .tooltipKey = "bar.annotate.tool-crop",
          .key = 'c'
      },
  };

  inline constexpr std::size_t kAnnotationToolCount = kAnnotationTools.size();

  constexpr std::size_t annotationToolIndex(AnnotationTool tool) noexcept { return static_cast<std::size_t>(tool); }
  constexpr const AnnotationToolInfo& annotationToolInfo(AnnotationTool tool) noexcept {
    return kAnnotationTools[annotationToolIndex(tool)];
  }

  static_assert(
      [] {
        for (std::size_t i = 0; i < kAnnotationTools.size(); ++i) {
          if (annotationToolIndex(kAnnotationTools[i].tool) != i) {
            return false;
          }
        }
        return annotationToolIndex(AnnotationTool::Crop) + 1 == kAnnotationTools.size();
      }(),
      "kAnnotationTools must list every AnnotationTool in enum order"
  );

  std::optional<AnnotationTool> annotationToolFromName(std::string_view name) noexcept;
  constexpr std::string_view annotationToolName(AnnotationTool tool) noexcept { return annotationToolInfo(tool).name; }
  constexpr bool annotationToolIsShape(AnnotationTool tool) noexcept { return annotationToolInfo(tool).shape; }
  constexpr bool annotationToolIsFreehand(AnnotationTool tool) noexcept { return annotationToolInfo(tool).freehand; }
  constexpr double annotationToolDefaultWidth(AnnotationTool tool) noexcept {
    return annotationToolInfo(tool).defaultWidth;
  }
  constexpr bool annotationToolUsesSize(AnnotationTool tool) noexcept { return annotationToolInfo(tool).usesSize; }
  constexpr bool annotationToolUsesColor(AnnotationTool tool) noexcept { return annotationToolInfo(tool).usesColor; }

  enum class AnnotationExport : std::uint8_t {
    Copy,
    Save,
    // Image mode only: deliver with the policy the plain screenshot would have used.
    Done,
  };

  enum class AnnotationMode : std::uint8_t {
    // Transparent overlay over the running desktop; Freeze captures the background.
    Live,
    // The whole desktop frozen per output.
    Frozen,
    // A single already-captured image, shown centered on one output.
    Image,
  };

  enum class AnnotationFillMode : std::uint8_t {
    Off,
    Semi,
    Opaque,
  };

  // The toolbar panel that is open. Only one is open at a time, so opening one closes the others.
  enum class AnnotationPanel : std::uint8_t {
    None,
    Stroke,
    Zoom,
    Capture,
    Backdrop,
  };

  struct AnnotationToolState {
    AnnotationTool tool = AnnotationTool::Brush;
    std::array<AnnotationColor, kAnnotationToolCount> color{};
    std::array<double, kAnnotationToolCount> width{};
    AnnotationFillMode fill = AnnotationFillMode::Off;
    // Each output's dragged toolbar spot survives across runs.
    std::unordered_map<std::string, AnnotationPoint> toolbarPositions;
  };

  struct AnnotationSwatch {
    AnnotationColor color;
    const char* tooltipKey;
  };

  inline constexpr std::array<AnnotationSwatch, 8> kAnnotationSwatches = {{
      {{.r = 0.96F, .g = 0.20F, .b = 0.28F, .a = 1.0F}, "bar.annotate.color-red"},
      {{.r = 1.00F, .g = 0.91F, .b = 0.20F, .a = 1.0F}, "bar.annotate.color-yellow"},
      {{.r = 0.20F, .g = 0.80F, .b = 0.40F, .a = 1.0F}, "bar.annotate.color-green"},
      {{.r = 0.20F, .g = 0.55F, .b = 1.00F, .a = 1.0F}, "bar.annotate.color-blue"},
      {{.r = 1.00F, .g = 0.60F, .b = 0.10F, .a = 1.0F}, "bar.annotate.color-orange"},
      {{.r = 0.70F, .g = 0.35F, .b = 0.95F, .a = 1.0F}, "bar.annotate.color-purple"},
      {{.r = 1.00F, .g = 1.00F, .b = 1.00F, .a = 1.0F}, "bar.annotate.color-white"},
      {{.r = 0.00F, .g = 0.00F, .b = 0.00F, .a = 1.0F}, "bar.annotate.color-black"},
  }};

  // S / M / L multiply the tool's own default width, so a preset means the same relative
  // weight for a 6 px brush and a 32 px blur.
  inline constexpr std::array<double, 3> kAnnotationSizePresets = {0.5, 1.0, 2.0};
  inline constexpr std::size_t kDefaultAnnotationSizePreset = 1;

  AnnotationToolState defaultAnnotationToolState();

  // Writes the state as the remembered-tools entries: tool, fill, toolbar positions and each tool's
  // width and color.
  void writeAnnotationToolState(
      const AnnotationToolState& state, const std::function<void(std::string_view key, std::string_view value)>& set
  );

  std::string_view annotationFillModeName(AnnotationFillMode mode) noexcept;
  std::optional<AnnotationFillMode> annotationFillModeFromName(std::string_view name) noexcept;
  AnnotationFillMode nextAnnotationFillMode(AnnotationFillMode mode, bool forward) noexcept;

  constexpr bool annotationToolAvailable(AnnotationTool tool, AnnotationMode mode) noexcept {
    return mode != AnnotationMode::Live || !annotationToolInfo(tool).needsBackground;
  }
  double clampAnnotationToolWidth(AnnotationTool tool, double width) noexcept;
  // The S / M / L preset nearest the tool's current width.
  std::size_t nearestAnnotationSizePreset(const AnnotationToolState& state, AnnotationTool tool) noexcept;

} // namespace screenshot::annotate
