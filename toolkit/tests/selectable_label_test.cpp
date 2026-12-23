#include "core/input/key_modifiers.h"
#include "core/text_clipboard.h"
#include "render/scene/input_dispatcher.h"
#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/controls/input.h"
#include "ui/controls/selectable_label.h"

#include <cstdlib>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
  class PreviewClipboard final : public TextClipboard {
  public:
    std::optional<std::string> clipboardText() override { return value; }
    void setClipboardText(std::string text) override { value = std::move(text); }

    std::string value;
  };

  void pointerSelectionChecks() {
    UiTestRenderer renderer;
    PreviewClipboard clipboard;
    Input::setTextClipboard(&clipboard);
    Node scene;
    scene.setSize(300, 200);
    auto text = std::make_unique<SelectableLabel>();
    const std::string source = "é<&\n日本語 with words that wrap in the preview";
    const std::string markup =
        "<span foreground='#ff0000'>é&lt;&amp;</span>\n日本語 with words that wrap in the preview";
    text->label().setFontFamily("monospace");
    text->setText(markup, true);
    auto* area = text.get();
    scene.addChild(std::move(text));
    LayoutConstraints constraints;
    constraints.setExactWidth(115.0F);
    const auto size = area->measure(renderer, constraints);
    area->arrange(renderer, {18.0F, 25.0F, size.width, size.height});
    TEST_CHECK(size.height > renderer.fontRowExtent(area->label().font()) * 2);
    InputDispatcher dispatcher;
    dispatcher.setSceneRoot(&scene);
    const float firstLine = 25.0F + area->label().baselineOffset() - 3.0F;
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 1, 1, false));
    dispatcher.pointerMotion(150.0F, firstLine, 2);
    TEST_CHECK(dispatcher.pointerButton(150.0F, firstLine, BTN_LEFT, false, 3, 3, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == "é<&");
    const float belowText = 25.0F + size.height + 5.0F;
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 4, 4, false));
    dispatcher.pointerMotion(150.0F, belowText, 5);
    TEST_CHECK(dispatcher.pointerButton(150.0F, belowText, BTN_LEFT, false, 6, 6, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == source);
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 7, 7, false));
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, false, 8, 8, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_a, KeyMod::Ctrl));
    TEST_CHECK(area->selectedText() == source);
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == source);
    TEST_CHECK(area->label().text() == markup);
    area->arrange(renderer, {18.0F, 25.0F, size.width, size.height});
    TEST_CHECK(area->selectedText() == source);
    area->setText("new text");
    TEST_CHECK(!area->selectionKey(XKB_KEY_c, KeyMod::Ctrl));
    area->arrange(renderer, {18.0F, 25.0F, size.width, size.height});
    TEST_CHECK(area->selectedText().empty());
    auto geometry = renderer.makeTextSelectionLayout(
        markup, area->label().font(), 115.0F, 0, TextAlign::Start, TextEllipsize::End, true
    );
    TEST_CHECK(geometry && geometry->text() == source && geometry->rects(0, source.size()).size() > 2);
    Input::setTextClipboard(nullptr);
  }

} // namespace

int main() { pointerSelectionChecks(); }
