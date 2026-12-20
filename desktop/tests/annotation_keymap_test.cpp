#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "screenshot/annotate/keymap.h"
#include "test_check.h"

namespace {

  using screenshot::annotate::AnnotationKeyAction;
  using screenshot::annotate::AnnotationKeyCommand;
  using screenshot::annotate::annotationKeyCommand;
  using screenshot::annotate::AnnotationTool;

  constexpr AnnotationKeyCommand action(AnnotationKeyAction value) { return {.action = value}; }

  void testPlainKeysPickToolsWhateverTheCase() {
    TEST_CHECK(
        annotationKeyCommand(XKB_KEY_m, 0)
        == (AnnotationKeyCommand{.action = AnnotationKeyAction::SelectTool, .tool = AnnotationTool::Move})
    );
    TEST_CHECK(
        annotationKeyCommand(XKB_KEY_C, KeyMod::Shift)
        == (AnnotationKeyCommand{.action = AnnotationKeyAction::SelectTool, .tool = AnnotationTool::Crop})
    );
    TEST_CHECK(annotationKeyCommand(XKB_KEY_z, 0) == action(AnnotationKeyAction::Freeze));
    TEST_CHECK(
        annotationKeyCommand(XKB_KEY_3, 0) == (AnnotationKeyCommand{.action = AnnotationKeyAction::Color, .swatch = 2})
    );
    TEST_CHECK(annotationKeyCommand(XKB_KEY_bracketleft, 0) == action(AnnotationKeyAction::Thinner));
    TEST_CHECK(!annotationKeyCommand(XKB_KEY_9, 0).has_value());
  }

  void testCtrlShortcutsWinOverToolKeys() {
    TEST_CHECK(annotationKeyCommand(XKB_KEY_z, KeyMod::Ctrl) == action(AnnotationKeyAction::Undo));
    TEST_CHECK(annotationKeyCommand(XKB_KEY_Z, KeyMod::Ctrl | KeyMod::Shift) == action(AnnotationKeyAction::Redo));
    TEST_CHECK(annotationKeyCommand(XKB_KEY_equal, KeyMod::Ctrl) == action(AnnotationKeyAction::ZoomIn));
    TEST_CHECK(annotationKeyCommand(XKB_KEY_r, KeyMod::Ctrl) == action(AnnotationKeyAction::CaptureRegion));
    // Ctrl, Alt or Super on a tool key is not the tool.
    TEST_CHECK(!annotationKeyCommand(XKB_KEY_b, KeyMod::Ctrl).has_value());
    TEST_CHECK(!annotationKeyCommand(XKB_KEY_b, KeyMod::Alt).has_value());
  }

  void testConfiguredCopyBindingAndEnter() {
    KeybindMatcher::setMatcher(KeybindAction::Copy, [](std::uint32_t sym, std::uint32_t modifiers) {
      return sym == XKB_KEY_c && modifiers == KeyMod::Ctrl;
    });
    TEST_CHECK(annotationKeyCommand(XKB_KEY_c, KeyMod::Ctrl) == action(AnnotationKeyAction::Copy));
    TEST_CHECK(annotationKeyCommand(XKB_KEY_Return, 0) == action(AnnotationKeyAction::Done));
  }

} // namespace

int main() {
  testPlainKeysPickToolsWhateverTheCase();
  testCtrlShortcutsWinOverToolKeys();
  testConfiguredCopyBindingAndEnter();
  return 0;
}
