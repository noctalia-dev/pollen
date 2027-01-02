#include "config/config_service.h"
#include "scripting/luau_host.h"
#include "scripting/plugin_bindings.h"
#include "scripting/script_api_context.h"
#include "scripting/ui/ui_tree_reconciler.h"
#include "scripting/ui_prelude.h"
#include "shell/control_center/home_editor.h"
#include "shell/control_center/tabs/home_tab.h"
#include "shell/panel/panel_manager.h"
#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/builders.h"
#include "wayland/wayland_seat.h"

#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>

namespace {
  template <typename T> std::vector<T*> descendants(Node& root) {
    std::vector<T*> found;
    const auto visit = [&](this const auto& self, Node& node) -> void {
      for (const auto& child : node.children()) {
        if (auto* match = dynamic_cast<T*>(child.get())) {
          found.push_back(match);
        } else {
          self(*child);
        }
      }
    };
    visit(root);
    return found;
  }

  void editHome(UiTestRenderer& renderer, ConfigService& config) {
    using Type = PointerEvent::Type;
    using Lane = std::vector<std::string>;
    UiPhaseScope layout(UiPhase::Layout);
    for (const bool rtl : {false, true}) {
      Style::setRtl(rtl);
      auto draft = config.config().controlCenter;
      draft.homeLeft = {"tile:wifi", "tile:bluetooth", "test/missing:card"};
      draft.homeRight.clear();
      std::unique_ptr<Node> scene;
      auto home =
          std::make_unique<HomeTab>(ControlCenterServices{.config = &config}, [](std::string_view tab) { return tab; });
      control_center::HomeEditor editor(std::move(home), draft, nullptr);
      const auto mount = [&] {
        editor.unmount();
        scene = ui::node({.width = 1280, .height = 720});
        editor.mount(*scene, {}, config.config(), 100, 550);
        scene->layout(renderer);
        editor.layout(renderer);
        auto views = descendants<ScrollView>(*scene);
        TEST_CHECK(views.size() == 3);
        return views;
      };
      auto views = mount();
      const auto press = [&](const Node& item) {
        float x, y;
        Node::absolutePosition(&item, x, y);
        x += item.width() * .5F;
        y += item.height() * .5F;
        editor.onPointerEvent({.type = Type::Enter, .sx = x, .sy = y});
        editor.onPointerEvent({.type = Type::Button, .sx = x, .sy = y, .button = BTN_LEFT, .pressed = true});
        TEST_CHECK(editor.active());
      };
      const auto drop = [&](float x, float y) {
        editor.onPointerEvent({.type = Type::Motion, .sx = x, .sy = y});
        TEST_CHECK(editor.onPointerEvent({.type = Type::Button, .sx = x, .sy = y, .button = BTN_LEFT}));
      };

      // A missing control remains draggable. Drop it between the two tiles.
      const auto left = views[0]->contentViewportRect();
      press(*views[0]->content()->children().back());
      drop(left.x + left.width * .5F, left.y + 10);
      TEST_CHECK(draft.homeLeft == Lane{"tile:wifi", "test/missing:card", "tile:bluetooth"});

      views = mount();
      const auto right = views[1]->contentViewportRect();
      press(*descendants<SplitButton>(*views[0]).front());
      drop(right.x + 20, right.y + 40);
      TEST_CHECK(draft.homeLeft == Lane{"test/missing:card", "tile:bluetooth"});
      TEST_CHECK(draft.homeRight == Lane{"tile:wifi"});

      // Scroll the source column during a drag, then drop below the last visible row.
      draft.homeLeft = Lane(20, "spacer");
      draft.homeLeft.insert(draft.homeLeft.begin(), "calendar");
      views = mount();
      press(*views[0]->content()->children().front());
      const float x = left.x + 20, y = left.y + left.height - 2;
      editor.onPointerEvent({.type = Type::Motion, .sx = x, .sy = y});
      TEST_CHECK(editor.scrollOnDrag(x, y, 16.F));
      for (int i = 0; i < 100 && views[0]->scrollOffset() < views[0]->maxScrollOffset(); ++i) {
        TEST_CHECK(editor.scrollOnDrag(x, y, 16.F));
      }
      TEST_CHECK(views[0]->scrollOffset() == views[0]->maxScrollOffset());
      drop(x, y);
      TEST_CHECK(draft.homeLeft.size() == 21 && draft.homeLeft.back() == "calendar");
    }
    Style::setRtl(false);
  }

  void pluginControls(UiTestRenderer& renderer) {
    using namespace std::chrono_literals;
    scripting::ScriptApiContext api;
    const auto bind = [](LuauHost& host, scripting::PluginBindingContext& ctx) {
      ctx.ownerId = host.context().runtimeName;
      scripting::registerPluginBindings(host.context().thread, &ctx);
      TEST_CHECK(host.exec("=ui-prelude", scripting::kUiPrelude));
    };
    scripting::PluginBindingContext tile;
    LuauHost action(api, tile, "test/recorder:record", {}, nullptr);
    bind(action, tile);
    TEST_CHECK(action.exec("=record", R"(
      local active = false
      control.setLabel("Record")
      control.setIcon("video")
      control.setActive(active)
      function onClick()
        active = not active
        control.setActive(active)
      end
    )"));
    TEST_CHECK(tile.patch.label == "Record" && tile.patch.iconOn == "video" && tile.patch.active == false);
    tile.beginCallback();
    TEST_CHECK(action.callGlobalWithBudget("onClick", 100ms));
    TEST_CHECK(tile.patch.active == true);

    scripting::PluginBindingContext card;
    LuauHost counter(api, card, "test/recorder:counter", {}, nullptr);
    bind(counter, card);
    TEST_CHECK(counter.exec("=counter", R"(
      local count = 0
      function update()
        control.render(ui.column({gap = 8}, {
          ui.label({text = "Count " .. tostring(count)}),
          ui.button({key = "inc", text = "Increment", onClick = "increment"})
        }))
      end
      function increment()
        count += 1
        update()
      end
    )"));
    TEST_CHECK(counter.callGlobalWithBudget("update", 100ms));
    UiPhaseScope layout(UiPhase::Layout);
    ui::UiTreeReconciler reconciler;
    auto host = ui::column({});
    const auto render = [&](std::string_view expected) {
      TEST_CHECK(card.patch.uiTree);
      reconciler.reconcile(*host, *card.patch.uiTree, renderer);
      const auto labels = descendants<Label>(*host);
      TEST_CHECK(!labels.empty() && labels.front()->text() == expected);
      const auto buttons = descendants<Button>(*host);
      TEST_CHECK(buttons.size() == 1);
      return buttons.front();
    };
    auto* button = render("Count 0");
    card.beginCallback();
    TEST_CHECK(counter.callGlobalWithBudget("increment", 100ms));
    TEST_CHECK(render("Count 1") == button);
    reconciler.reset();
    host = ui::column({});
    render("Count 1");
    reconciler.reset();
  }

  // The percentage stays at the far end while the fill grows from the leading one.
  void filledSlider(UiTestRenderer& renderer) {
    UiPhaseScope layout(UiPhase::Layout);
    for (const bool rtl : {false, true}) {
      Style::setRtl(rtl);
      auto slider = ui::slider({.controlHeight = 38, .width = 200});
      slider->setFilled(1.0F);
      slider->setGlyph("volume");
      slider->setText("100%");
      for (const double value : {0.0, 3.0, 50.0, 93.0, 100.0}) {
        slider->setValue(value);
        slider->layout(renderer);
        const auto labels = descendants<Label>(*slider);
        TEST_CHECK(labels.size() == 1);
        const auto& label = *labels.front();
        TEST_NEAR(rtl ? label.x() : 200 - label.x() - label.width(), Style::spaceMd, 0.01F);
        const auto& fill = *slider->children()[1];
        TEST_NEAR(fill.width(), static_cast<float>(value * 2), 0.01F);
        TEST_NEAR(fill.x(), rtl ? 200 - fill.width() : 0, 0.01F);
      }
    }
    Style::setRtl(false);
  }
} // namespace

void checkHomeControls() {
  PanelManager panels;
  UiTestRenderer renderer;
  pluginControls(renderer);
  filledSlider(renderer);
  ConfigService config;
  editHome(renderer, config);
  HomeTab home({.config = &config}, [](std::string_view tab) { return tab; });
  std::unique_ptr<Flex> root;
  const auto mount = [&](std::vector<std::string> left, std::vector<std::string> right, float height = 412) {
    if (root) {
      home.onClose();
      root.reset();
    }
    TEST_CHECK(config.applyOverridesJson(
        {{"control_center.home_left", left}, {"control_center.home_right", right}}, nullptr, false
    ));
    const bool compact = left.empty() || right.empty();
    TEST_CHECK(home.compact() == compact);
    root = home.create();
    home.setActive(true);
    home.update(renderer);
    home.layout(renderer, compact ? 322 : 672, height);
    home.onFrameTick(0, renderer);
    return descendants<ScrollView>(*root);
  };
  auto stacks = mount({"tile:wifi", "tile:bluetooth", "tile:caffeine", "volume", "tile:audio"}, {"calendar"});
  TEST_CHECK(stacks.size() == 2);
  TEST_NEAR(stacks[0]->width(), stacks[1]->width(), 1.0F);
  const auto tiles = descendants<SplitButton>(*stacks[0]);
  TEST_CHECK(tiles.size() == 4 && tiles[0]->width() > 0);
  TEST_NEAR(tiles[0]->width(), tiles[1]->width(), 1.0F);
  TEST_NEAR(tiles[2]->width(), stacks[0]->content()->width(), 1.0F);
  TEST_NEAR(tiles[3]->width(), tiles[2]->width(), 1.0F);
  const auto sliders = descendants<Slider>(*stacks[0]);
  TEST_CHECK(sliders.size() == 1);
  TEST_CHECK(descendants<Button>(*sliders.front()->inputArea()).size() == 1);
  TEST_CHECK(!descendants<Label>(*stacks[1]).front()->text().empty());

  stacks = mount({}, {"tile:recorder", "tile:replay"});
  const auto pair = descendants<SplitButton>(*stacks.front());
  TEST_CHECK(pair.size() == 2 && !pair.front()->details());
  TEST_CHECK(!pair.front()->action().enabled() && !pair.front()->action().selected());
  TEST_CHECK(!pair.back()->action().enabled() && pair.back()->details() && !pair.back()->details()->visible());
  TEST_NEAR(pair.front()->width(), pair.back()->width(), 1.0F);
  TEST_NEAR(pair.back()->action().width(), pair.back()->width(), 1.0F);

  stacks = mount(
      {"tile:wifi", "tile:bluetooth", "tile:caffeine", "tile:audio", "tile:mic_mute", "tile:media", "tile:session"},
      {"volume"}, 100
  );
  TEST_CHECK(descendants<SplitButton>(*stacks[0]).size() == 7);
  TEST_CHECK(stacks[0]->scrollable() && !stacks[1]->scrollable());
  stacks[0]->setScrollOffset(30);
  TEST_CHECK(stacks[0]->scrollOffset() > 0 && stacks[1]->scrollOffset() == 0);
  stacks = mount({}, {"clock"});
  TEST_CHECK(stacks.size() == 1 && !stacks.front()->scrollable());
  const auto& clock = stacks.front()->content()->children();
  TEST_CHECK(clock.size() == 1 && clock.front()->height() > 300);
  stacks = mount({"calendar"}, {});
  TEST_CHECK(stacks.size() == 1 && !descendants<Label>(*root).empty());
  stacks = mount({}, {"volume", "spacer", "microphone", "spacer", "system"});
  const auto spacers = descendants<Spacer>(*stacks.front());
  TEST_CHECK(spacers.size() == 2 && spacers.front()->height() > 0);
  TEST_NEAR(spacers.front()->height(), spacers.back()->height(), 1.0F);
  const auto* content = stacks.front()->content();
  const auto& stats = content->children().back();
  TEST_NEAR(stats->y() + stats->height(), stacks.front()->contentViewportHeight(), 1.0F);
  TEST_CHECK(!stacks.front()->scrollable());
  stacks =
      mount({}, {"clock", "profile", "spacer", "tile:wifi", "spacer", "volume", "microphone", "spacer", "system"}, 200);
  for (int pass = 0; pass < 5; ++pass) {
    root->markLayoutDirty();
    home.layout(renderer, 322, 200);
  }
  TEST_CHECK(stacks.front()->scrollable());
  for (const auto* spacer : descendants<Spacer>(*stacks.front())) {
    TEST_NEAR(spacer->height(), 0.0F, 0.01F);
  }
  const auto& last = stacks.front()->content()->children().back();
  TEST_NEAR(last->y() + last->height(), stacks.front()->content()->height(), 1.0F);
  stacks = mount({"spacer", "battery"}, {"spacer", "spacer", "test/missing:card"});
  TEST_CHECK(stacks.size() == 2 && !stacks[0]->visible() && !stacks[1]->visible());
  TEST_CHECK(mount({}, {}).empty());
  const auto recovery = descendants<Button>(*root);
  TEST_CHECK(recovery.size() == 1 && recovery.front()->width() > 0);
  home.onClose();
  TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
}
