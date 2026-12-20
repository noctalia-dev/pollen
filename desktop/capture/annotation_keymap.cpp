#include "capture/annotation_keymap.h"

#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"

namespace capture {
  namespace {

    std::optional<AnnotationKeyCommand> command(AnnotationKeyAction action) {
      return AnnotationKeyCommand{.action = action};
    }

    std::optional<AnnotationKeyCommand> pick(AnnotationTool tool) {
      return AnnotationKeyCommand{.action = AnnotationKeyAction::SelectTool, .tool = tool};
    }

    std::optional<AnnotationKeyCommand> plainKeyCommand(std::uint32_t sym) {
      switch (sym) {
      case XKB_KEY_m:
      case XKB_KEY_M:
        return pick(AnnotationTool::Move);
      case XKB_KEY_b:
      case XKB_KEY_B:
        return pick(AnnotationTool::Brush);
      case XKB_KEY_h:
      case XKB_KEY_H:
        return pick(AnnotationTool::Highlighter);
      case XKB_KEY_l:
      case XKB_KEY_L:
        return pick(AnnotationTool::Line);
      case XKB_KEY_a:
      case XKB_KEY_A:
        return pick(AnnotationTool::Arrow);
      case XKB_KEY_s:
      case XKB_KEY_S:
        return pick(AnnotationTool::Rectangle);
      case XKB_KEY_o:
      case XKB_KEY_O:
        return pick(AnnotationTool::Circle);
      case XKB_KEY_t:
      case XKB_KEY_T:
        return pick(AnnotationTool::Text);
      case XKB_KEY_n:
      case XKB_KEY_N:
        return pick(AnnotationTool::Numbering);
      case XKB_KEY_u:
      case XKB_KEY_U:
        return pick(AnnotationTool::Blur);
      case XKB_KEY_e:
      case XKB_KEY_E:
        return pick(AnnotationTool::Eraser);
      case XKB_KEY_c:
      case XKB_KEY_C:
        return pick(AnnotationTool::Crop);
      case XKB_KEY_f:
      case XKB_KEY_F:
        return command(AnnotationKeyAction::CycleFill);
      case XKB_KEY_z:
      case XKB_KEY_Z:
        return command(AnnotationKeyAction::Freeze);
      case XKB_KEY_p:
      case XKB_KEY_P:
        return command(AnnotationKeyAction::ToggleCursor);
      case XKB_KEY_1:
      case XKB_KEY_2:
      case XKB_KEY_3:
      case XKB_KEY_4:
      case XKB_KEY_5:
      case XKB_KEY_6:
      case XKB_KEY_7:
      case XKB_KEY_8:
        return AnnotationKeyCommand{.action = AnnotationKeyAction::Color, .swatch = sym - XKB_KEY_1};
      case XKB_KEY_bracketleft:
        return command(AnnotationKeyAction::Thinner);
      case XKB_KEY_bracketright:
        return command(AnnotationKeyAction::Thicker);
      default:
        return std::nullopt;
      }
    }

  } // namespace

  std::optional<AnnotationKeyCommand> annotationKeyCommand(std::uint32_t sym, std::uint32_t modifiers) {
    const bool ctrl = (modifiers & KeyMod::Ctrl) != 0;
    const bool shift = (modifiers & KeyMod::Shift) != 0;

    if (ctrl) {
      if (sym == XKB_KEY_0 || sym == XKB_KEY_KP_0) {
        return command(AnnotationKeyAction::ResetView);
      }
      if (sym == XKB_KEY_minus || sym == XKB_KEY_KP_Subtract) {
        return command(AnnotationKeyAction::ZoomOut);
      }
      if (sym == XKB_KEY_plus || sym == XKB_KEY_equal || sym == XKB_KEY_KP_Add) {
        return command(AnnotationKeyAction::ZoomIn);
      }
      if (sym == XKB_KEY_r || sym == XKB_KEY_R) {
        return command(AnnotationKeyAction::CaptureRegion);
      }
      if (sym == XKB_KEY_w || sym == XKB_KEY_W) {
        return command(AnnotationKeyAction::CaptureWindow);
      }
      if (sym == XKB_KEY_z || sym == XKB_KEY_Z) {
        return command(shift ? AnnotationKeyAction::Redo : AnnotationKeyAction::Undo);
      }
      if (sym == XKB_KEY_y || sym == XKB_KEY_Y) {
        return command(AnnotationKeyAction::Redo);
      }
    }
    if (KeybindMatcher::matches(KeybindAction::Copy, sym, modifiers)) {
      return command(AnnotationKeyAction::Copy);
    }
    if (KeybindMatcher::matches(KeybindAction::Save, sym, modifiers)) {
      return command(AnnotationKeyAction::Save);
    }
    if (KeySymbol::isEnter(sym)) {
      return command(AnnotationKeyAction::Done);
    }
    if (ctrl || (modifiers & (KeyMod::Alt | KeyMod::Super)) != 0) {
      return std::nullopt;
    }
    return plainKeyCommand(sym);
  }

} // namespace capture
