#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/controls/collapsible.h"

#include <memory>
#include <xkbcommon/xkbcommon-keysyms.h>

int main() {
  KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
    return !mods && KeySymbol::isEnterOrSpace(key);
  });
  AnimationManager animations;
  Collapsible section;
  section.setAnimationManager(&animations);
  auto* header = section.headerInput();
  auto body = std::make_unique<InputArea>();
  body->setFocusable(true);
  auto* field = body.get();
  section.setBody(std::move(body));
  int changes = 0;
  section.setOnToggle([&](bool open) {
    TEST_CHECK(open == section.expanded());
    ++changes;
  });

  InputDispatcher dispatcher;
  dispatcher.setSceneRoot(&section);
  TEST_CHECK(dispatcher.firstTabFocusUnder(&section) == header);
  TEST_CHECK(dispatcher.lastTabFocusUnder(&section) == header);
  dispatcher.setFocus(header);
  dispatcher.keyEvent(XKB_KEY_Return, 0, 0, true);
  TEST_CHECK(changes == 1 && section.expanded());
  TEST_CHECK(dispatcher.lastTabFocusUnder(&section) == field);
  animations.tick(Style::animNormal);
  dispatcher.keyEvent(XKB_KEY_space, 0, 0, true);
  TEST_CHECK(changes == 2 && !section.expanded());
  TEST_CHECK(dispatcher.lastTabFocusUnder(&section) == header);
  section.setExpandedImmediate(true);
  TEST_CHECK(changes == 2 && dispatcher.lastTabFocusUnder(&section) == field);

  UiTestRenderer renderer;
  field->setSize(200, 60);
  auto summary = std::make_unique<InputArea>();
  summary->setSize(200, 40);
  summary->setFocusable(true);
  auto* control = summary.get();
  int clicks = 0;
  summary->setOnClick([&](const auto&) { ++clicks; });
  section.setSummary(std::move(summary));
  LayoutConstraints constraints;
  constraints.setExactWidth(200);
  auto layout = [&] {
    const auto size = section.measure(renderer, constraints);
    section.arrange(renderer, {0, 0, size.width, size.height});
    TEST_NEAR(section.height(), size.height, 0.01F);
  };
  section.setExpandedImmediate(false);
  layout();
  const float closed = section.height();
  const float top = control->y();
  TEST_NEAR(top, header->height(), 0.01F);
  TEST_NEAR(closed, top + 40, 0.01F);
  TEST_CHECK(dispatcher.lastTabFocusUnder(&section) == control);
  dispatcher.pointerEnter(10, top + 10, 1);
  dispatcher.pointerButton(10, top + 10, BTN_LEFT, true, 2, 10, false);
  dispatcher.pointerButton(10, top + 10, BTN_LEFT, false, 3, 20, false);
  TEST_CHECK(clicks == 1 && !section.expanded());
  section.setExpandedImmediate(true);
  layout();
  TEST_NEAR(control->y(), top, 0.01F);
  TEST_NEAR(section.height(), closed + 60, 0.01F);
  TEST_CHECK(dispatcher.lastTabFocusUnder(&section) == field);
  dispatcher.setFocus(header);
  dispatcher.cycleTabFocus(false);
  TEST_CHECK(dispatcher.focusedArea() == control);
  auto backdrop = std::make_unique<Node>();
  auto* surface = backdrop.get();
  section.setSurface(std::move(backdrop), 8);
  layout();
  TEST_NEAR(surface->y(), top + 8, 0.01F);
  TEST_NEAR(surface->height(), 40 + 60 - 8, 0.01F);
  section.setExpandedImmediate(false);
  layout();
  TEST_NEAR(surface->height(), 40 - 8, 0.01F);
  section.setExpandedImmediate(true);
  section.setSummary(nullptr);
  layout();
  TEST_NEAR(section.height(), top + 60, 0.01F);

  auto label = std::make_unique<Node>();
  label->setSize(60, 20);
  auto* caption = label.get();
  section.setHeader(std::move(label), true);
  layout();
  TEST_CHECK(caption->x() > 40 && caption->x() < 70);
  TEST_NEAR(caption->width(), 60, 0.01F);
}
