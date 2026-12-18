#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "tests/test_check.h"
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
}
