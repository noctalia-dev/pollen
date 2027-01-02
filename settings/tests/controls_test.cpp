#include "app/navigation.h"
#include "app/window.h"
#include "backends/desktop/bars.h"
#include "core/application_identity.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "dialogs/dialogs.h"
#include "features/apps/startup_view.h"
#include "features/environment/view.h"
#include "features/widgets/widget_labels.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/bluetooth.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/network.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/text/font_family.h"
#include "schemas.h"
#include "test_check.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/selectable_label.h"
#include "ui/drag_drop_controller.h"
#include "ui/font_control.h"
#include "ui/option_section.h"
#include "ui/ui_parts.h"
#include "ui_test_renderer.h"

#include <cmath>
#include <cstdlib>
#include <wayland-client-protocol.h>
#include <xkbcommon/xkbcommon-keysyms.h>

using namespace pollen;

namespace {
  template <typename T> T& child(Node& parent, std::size_t index) {
    return dynamic_cast<T&>(*parent.children().at(index));
  }

  void submit(Input& input, std::string_view text) {
    input.setValue(text);
    input.inputArea()->dispatchFocusLoss();
  }

  // Settings also runs without Pollen Desktop, which supplies the defaults and the saved values.
  void windowStyle() {
    const auto size = desktop::ipc::fonts::id(desktop::ipc::fonts::size);
    const auto scale = [](double points) {
      return static_cast<float>(text::pixelsFromPoints(points)) / Style::fontSizeBody;
    };
    Model model;
    RenderContext render;
    applyWindowStyle(model, render, Effect::Theme | Effect::Font);
    TEST_NEAR(render.textScale(), scale(desktop::ipc::fonts::defaultSize), 0.001F);
    TEST_CHECK(Style::cornerRadiusScale() == 1.F);
    TEST_CHECK(interfaceScale(model) == 1.F);
    TEST_CHECK(Style::buttonBordersEnabled() && styleEnabled(model, "shell.animation.enabled"));

    TEST_CHECK(model.state.load(size, 8.0, std::nullopt));
    TEST_CHECK(model.state.load("shell.corner_radius_scale", 0.0, std::nullopt));
    TEST_CHECK(model.state.load("shell.button_borders", false, std::nullopt));
    applyWindowStyle(model, render, Effect::Theme | Effect::Font);
    TEST_NEAR(render.textScale(), scale(8), 0.001F);
    TEST_CHECK(Style::cornerRadiusScale() == 0.F && !Style::buttonBordersEnabled());

    TEST_CHECK(model.state.load(size, std::nullopt, 9.0));
    TEST_CHECK(model.state.load("accessibility.ui_scale", std::nullopt, 1.25));
    TEST_CHECK(model.state.load("shell.corner_radius_scale", std::nullopt, 0.5));
    TEST_CHECK(model.state.load("shell.button_borders", std::nullopt, false));
    applyWindowStyle(model, render, Effect::Theme | Effect::Font);
    TEST_NEAR(render.textScale(), scale(9), 0.001F);
    TEST_CHECK(interfaceScale(model) == 1.25F);
    TEST_CHECK(model.state.set("accessibility.ui_scale", 75));
    TEST_CHECK(interfaceScale(model) == 0.75F);
    TEST_CHECK(Style::cornerRadiusScale() == 0.5F && !Style::buttonBordersEnabled());

    TEST_CHECK(model.state.set("shell.corner_radius_scale", 0));
    applyWindowStyle(model, render, Effect::Theme);
    TEST_CHECK(Style::cornerRadiusScale() == 0.F);
    Style::setCornerRadiusScale(1.F);
    Style::setButtonBordersEnabled(true);
  }

  void displayExceptions() {
    Model model;
    auto bar = Model::defaultSurface("main");
    bar.base["bar.center"] = StringList{"media", "clock"};
    Setting enabled("widget.media.enabled", "widget", "header", Owner::Shell, Control::Toggle, true);
    enabled.storage = Storage::Widget;
    enabled.widget = std::make_shared<WidgetField>();
    bar.overrides["HDMI-A-1"]["bar.thickness"] = 42;
    bar.widgets["HDMI-A-1"]["media"].values[enabled.id] = false;
    bar.overrides["DP-1"] = {};
    bar.widgets["DP-1"]["media"].fileActions["right"] = "none";
    TEST_CHECK(customizedDisplay(bar, "HDMI-A-1"));
    TEST_CHECK(customizedDisplay(bar, "HDMI-A-1", "media"));
    TEST_CHECK(!customizedDisplay(bar, "HDMI-A-1", "clock"));
    TEST_CHECK(customizedDisplay(bar, "DP-1", "media"));
    model.loadBars({bar}, {});
    model.selectWidget("media");
    TEST_CHECK(displayException(model, enabled) == "Customized on HDMI-A-1");
    TEST_CHECK(displayException(model, nullptr, "right") == "Customized on DP-1");
    TEST_CHECK(displayException(model, setting("bar.thickness")) == "Customized on HDMI-A-1");
    bar.widgets["DP-1"]["media"].values[enabled.id] = true;
    model.loadBars({bar}, {});
    TEST_CHECK(displayException(model, enabled) == "Customized on 2 displays");
    model.selectMonitorScope("HDMI-A-1");
    TEST_CHECK(displayException(model, enabled).empty());
  }

  void widgetNames() {
    Model model;
    model.widgetTypes = {{"clock", "Clock", "clock"}, {"a.b/tools:weather", "Weather", "sun"}};
    auto bar = Model::defaultSurface("main");
    bar.base["bar.start"] = StringList{"personal_clock", "group:one"};
    bar.base["bar.center"] = StringList{"clock_9", "missing_plugin"};
    bar.base["bar.end"] = StringList{};
    bar.groups[""].groups.push_back({.token = "group:one", .members = {"clock", "a_b/tools:weather_7"}});
    bar.overrides["DP-1"]["bar.start"] = StringList{};
    model.loadBars(
        {bar},
        {{"personal_clock", {.type = "clock"}},
         {"clock_9", {.type = "clock"}},
         {"a_b/tools:weather_7", {.type = "a.b/tools:weather"}}}
    );
    const auto shared = widgetOptions(model);
    TEST_CHECK(shared.at("personal_clock").label == "Clock 1");
    TEST_CHECK(shared.at("clock").label == "Clock 2");
    TEST_CHECK(shared.at("clock_9").label == "Clock 3");
    TEST_CHECK(shared.at("a_b/tools:weather_7").label == "Weather");
    TEST_CHECK(shared.at("a_b/tools:weather_7").icon == "sun");
    TEST_CHECK(shared.at("missing_plugin").label == "Unknown widget");
    model.selectMonitorScope("DP-1");
    TEST_CHECK(widgetOptions(model).at("clock_9").label == "Clock");
  }

  void categoryNavigation() {
    UiTestRenderer renderer;
    Navigation nav;
    nav.start({domains().back().id, {}});
    const auto open = [&](Location target) { nav.open(std::move(target), {}); };
    auto compact = categoryList(nav, true, open);
    compact->setSize(168, 420);
    compact->layout(renderer);
    auto& last = child<Button>(*compact->content(), domains().size() - 1);
    TEST_CHECK(last.selected() && compact->scrollOffset() > 0);
    TEST_CHECK(last.y() >= compact->scrollOffset());
    TEST_CHECK(last.y() + last.height() <= compact->scrollOffset() + compact->contentViewportHeight());

    auto list = categoryList(nav, false, open);
    list->setSize(204, 620);
    list->layout(renderer);
    TEST_CHECK(!list->scrollable());
    for (const auto* id : {"displays", "sound"}) {
      const auto it = std::ranges::find(domains(), id, &Domain::id);
      TEST_CHECK(it != domains().end());
      auto& button = child<Button>(*list->content(), static_cast<std::size_t>(it - domains().begin()));
      button.inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
      TEST_CHECK(nav.atCategory() && nav.location() == (Location{id, id}));
    }
  }

  void sectionNavigation() {
    Navigation nav;
    const Location displays{"displays", "displays"};
    const Location connections{"connections", {}};
    nav.start({"displays", "nightlight"});
    TEST_CHECK(nav.atCategory() && nav.location() == displays);
    TEST_CHECK(nav.sectionTarget() == &page("nightlight") && nav.isExpanded("nightlight"));
    for (const auto* id : {desktop::ipc::network::page, desktop::ipc::bluetooth::page}) {
      nav.open({"connections", id}, {});
      TEST_CHECK(nav.atCategory() && nav.location() == connections);
      TEST_CHECK(nav.sectionTarget() == &page(id) && nav.isExpanded(id));
      nav.clearSectionTarget();
    }
    TEST_CHECK(nav.canGoBack());
    nav.back();
    TEST_CHECK(nav.location() == displays && nav.isExpanded("nightlight"));
    TEST_CHECK(!nav.canGoBack() && nav.canGoForward());
    nav.forward();
    TEST_CHECK(nav.location() == connections && !nav.canGoForward());
    TEST_CHECK(nav.isExpanded(desktop::ipc::network::page) && nav.isExpanded(desktop::ipc::bluetooth::page));
  }

  void reorderChips() {
    UiTestRenderer renderer;
    DragDropController controller;
    auto root = ui::box({.width = 640, .height = 360});
    controller.setOverlayRoot(root.get());
    const parts::ReorderLane left{controller, parts::ReorderKind::Home, "left", true};
    const parts::ReorderLane right{controller, parts::ReorderKind::Home, "right", true};
    const parts::ReorderLane bar{controller, parts::ReorderKind::Bar, "bar", true};
    const auto captionHeight = [&](std::string_view title) {
      std::vector<std::unique_ptr<Button>> actions;
      for (const auto* glyph : {"settings", "x"}) {
        actions.push_back(parts::button("", glyph, {}, ButtonVariant::Ghost, Style::controlHeightSm));
      }
      auto& config = *actions.front();
      auto& remove = *actions.back();
      auto chunk = parts::reorderChip(
          bar, 0, 290, 56, FlexDirection::Horizontal, "clock", title, "Move", {}, std::move(actions)
      );
      chunk->layout(renderer);
      auto& source = child<DragSource>(*chunk, 1);
      const auto caption = std::ranges::find_if(source.children(), [](const auto& node) {
        return dynamic_cast<Label*>(node.get()) != nullptr;
      });
      TEST_CHECK(caption != source.children().end());
      TEST_CHECK((*caption)->width() > 0 && (*caption)->x() + (*caption)->width() <= config.x());
      TEST_CHECK(config.x() + config.width() <= remove.x() && remove.x() + remove.width() <= source.width());
      return (*caption)->height();
    };
    TEST_CHECK(captionHeight("Clock") == captionHeight("Screen Recorder · screen_recorder_with_a_very_long_name_4"));
    int clicks = 0;
    auto chip = [&](const parts::ReorderLane& lane, std::size_t index, float x, float y, FlexDirection axis) {
      auto chunk = parts::reorderChip(lane, index, 160, 56, axis, "clock", "Clock", "Move", [&] { ++clicks; }, {});
      chunk->setPosition(x, y);
      chunk->layout(renderer);
      auto* area = child<DragSource>(*chunk, 1).inputArea();
      root->addChild(std::move(chunk));
      return area;
    };
    auto* home = chip(left, 2, 0, 0, FlexDirection::Vertical);
    chip(right, 0, 200, 0, FlexDirection::Vertical);
    chip(right, 0, 200, 60, FlexDirection::Horizontal);
    chip(right, 1, 360, 60, FlexDirection::Horizontal);
    auto empty = parts::insertionZone(right, 0, 160, 56, 4);
    empty->setPosition(200, 120);
    root->addChild(std::move(empty));
    chip({controller, parts::ReorderKind::Home, "disabled", false}, 0, 200, 180, FlexDirection::Vertical);
    auto* widget = chip(bar, 0, 0, 240, FlexDirection::Horizontal);
    chip(bar, 1, 200, 240, FlexDirection::Horizontal);
    std::string result;
    controller.setDropCallback([&](const std::string& callback, const std::string& source, const std::string& target) {
      result = callback + ":" + source + ":" + target;
    });
    const auto drop = [&](InputArea* area, float x, float y, bool cancel = false) {
      result.clear();
      float localX, localY;
      Node::mapFromScene(area, x, y, localX, localY);
      area->dispatchPress(8, 8, BTN_LEFT, true);
      area->dispatchMotion(localX, localY);
      if (cancel) {
        controller.cancel();
      }
      area->dispatchPress(localX, localY, BTN_LEFT, false);
      return result;
    };
    TEST_CHECK(drop(home, 280, 12) == "move-home-control:left|2:right|0");
    TEST_CHECK(drop(home, 280, 44) == "move-home-control:left|2:right|1");
    TEST_CHECK(drop(home, 240, 88) == "move-home-control:left|2:right|0");
    TEST_CHECK(drop(home, 320, 88) == "move-home-control:left|2:right|1");
    TEST_CHECK(drop(home, 400, 88) == "move-home-control:left|2:right|1");
    TEST_CHECK(drop(home, 480, 88) == "move-home-control:left|2:right|2");
    TEST_CHECK(drop(home, 280, 148) == "move-home-control:left|2:right|0");
    TEST_CHECK(drop(home, 280, 208).empty());
    TEST_CHECK(drop(home, 280, 12, true).empty());
    TEST_CHECK(drop(home, 320, 268).empty());
    TEST_CHECK(drop(widget, 320, 268) == "move-widget:bar|0:bar|2");
    TEST_CHECK(clicks == 0);
    home->dispatchPress(8, 8, BTN_LEFT, true);
    home->dispatchPress(8, 8, BTN_LEFT, false);
    TEST_CHECK(clicks == 1);
  }

  void reorderDrops() {
    using parts::reorderMove;
    const auto bar = reorderMove("move-widget", "bar.start|2", "bar.end|0");
    TEST_CHECK(bar && bar->kind == parts::ReorderKind::Bar);
    TEST_CHECK(bar->source == "bar.start" && bar->from == 2 && bar->destination == "bar.end" && bar->to == 0);
    const auto home = reorderMove("move-home-control", "left|0", "right|11");
    TEST_CHECK(home && home->kind == parts::ReorderKind::Home && home->to == 11);
    TEST_CHECK(!reorderMove("other", "left|0", "right|1"));
    TEST_CHECK(!reorderMove("move-widget", "bar.start", "bar.end|0"));
    TEST_CHECK(!reorderMove("move-widget", "bar.start|1x", "bar.end|0"));
    TEST_CHECK(!reorderMove("move-widget", "bar.start|", "bar.end|0"));
  }

  void environmentControls() {
    UiTestRenderer renderer;
    InputDispatcher input;
    Dialogs dialogs({input, [] {}, [] {}, [] {}});
    auto root = ui::box({.width = 740, .height = 640});
    input.setSceneRoot(root.get());
    SettingsState state;
    const VariableMap base{{"BROWSER", "firefox"}, {"EDITOR", "kate"}};
    const VariableMap local{{"EDITOR", "micro"}, {"LONG_VARIABLE_NAME_FOR_TESTING", "one=two words"}};
    TEST_CHECK(state.load(kEnvironment, base, local));
    const auto build = [&] {
      auto block = parts::column();
      environment::addControls(*block, dialogs, *state.find(kEnvironment), [&](VariableMap next) {
        TEST_CHECK(state.set(kEnvironment, next));
      });
      block->setSize(420, 400);
      block->layout(renderer);
      return block;
    };
    const auto activate = [](Node& row, std::size_t index) {
      child<Button>(row, index).inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
    };
    auto view = build();
    const auto value = [&](std::size_t row) -> Label& { return child<Label>(child<Flex>(*view, row), 1); };
    TEST_CHECK(value(0).x() == value(1).x() && value(1).x() == value(3).x());
    TEST_CHECK(value(1).text() == "firefox" && value(2).text() == "micro");

    const auto edit = [&](std::size_t row) {
      activate(child<Flex>(child<Flex>(*view, row), 2), 0);
      dialogs.sync(*root, renderer);
      TEST_CHECK(dialogs.visible());
    };
    const auto clear = [&](const std::string& key) {
      input.restoreTabFocus({.key = key});
      TEST_CHECK(input.focusedArea() && input.focusedArea()->tabFocusKey() == key);
      input.focusedArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
      dialogs.sync(*root, renderer);
      TEST_CHECK(!dialogs.isOpen());
      view = build();
    };
    // An unsaved rename must never remove another variable, even if the draft name collides.
    edit(3);
    auto& name = dynamic_cast<Input&>(*dialogs.body()->content()->children().at(1));
    name.selectAll();
    for (const auto key : std::u32string_view(U"EDITOR")) {
      name.inputArea()->dispatchKey(key, key, 0, true);
    }
    TEST_CHECK(name.value() == "EDITOR");
    clear("environment.remove");
    TEST_CHECK(view->children().size() == 4 && value(2).text() == "micro");
    edit(2);
    clear("environment.reset");
    TEST_CHECK(!state.find(kEnvironment)->overrideValue && value(2).text() == "kate");

    state.discard(Storage::Compositor);
    view = build();
    activate(child<Flex>(child<Flex>(*view, 2), 2), 1);
    view = build();
    TEST_CHECK(value(2).text() == "kate" && value(3).text() == "one=two words");
    activate(child<Flex>(child<Flex>(*view, 3), 2), 1);
    view = build();
    TEST_CHECK(!state.find(kEnvironment)->overrideValue && view->children().size() == 4);

    TEST_CHECK(setenv("POLLEN_VIEWER_TEST_ONLY", "sample value", 1) == 0);
    activate(*view->children().back(), 1);
    dialogs.sync(*root, renderer);
    TEST_CHECK(dialogs.visible() && input.focusedArea());
    for (const auto key : std::u32string_view(U"pollen_viewer_test_only")) {
      input.focusedArea()->dispatchKey(key, key, 0, true);
    }
    dialogs.sync(*root, renderer);
    const auto& rows = dialogs.body()->content()->children();
    TEST_CHECK(rows.size() == 2);
    auto& line = *rows.back();
    auto& detail = child<SelectableLabel>(child<Flex>(line, 0), 1);
    TEST_CHECK(!detail.visible() && detail.label().text().empty());
    input.focusedArea()->dispatchKey(XKB_KEY_Return, '\r', 0, true);
    TEST_CHECK(!detail.visible());
    activate(line, 1);
    TEST_CHECK(detail.visible() && detail.label().text() == "sample value");
    activate(line, 1);
    TEST_CHECK(!detail.visible() && detail.label().text().empty());
    dialogs.close();
    dialogs.sync(*root, renderer);
    TEST_CHECK(unsetenv("POLLEN_VIEWER_TEST_ONLY") == 0);
  }

  void startupControls() {
    UiTestRenderer renderer;
    StringList commands{"one", "two", "one"};
    startup::Command draft;
    const auto build = [&] {
      auto block = parts::column();
      startup::addControls(
          *block, commands,
          {
              .edit = [&](startup::Command command) { draft = std::move(command); },
              .change = [&](const StringList& next) { commands = next; },
          }
      );
      block->setSize(420, 400);
      block->layout(renderer);
      return block;
    };
    auto block = build();
    auto& first = child<Flex>(child<Flex>(*block, 0), 1);
    auto* handle = child<Button>(first, 0).inputArea();
    handle->dispatchPress(5, 5, BTN_LEFT, true);
    handle->dispatchMotion(5, 350);
    handle->dispatchPress(5, 350, BTN_LEFT, false);
    TEST_CHECK(commands == (StringList{"two", "one", "one"}));
    const auto activate = [&](std::size_t row, std::string_view key) {
      auto view = build();
      auto& line = child<Flex>(child<Flex>(*view, 0), row + 1);
      for (const auto& node : line.children()) {
        auto* button = dynamic_cast<Button*>(node.get());
        if (button && button->inputArea()->tabFocusKey() == key) {
          button->inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
          return;
        }
      }
      TEST_CHECK(false);
    };
    activate(0, "startup.0.arrow-down");
    TEST_CHECK(commands == (StringList{"one", "two", "one"}));
    activate(2, "startup.2.pencil");
    TEST_CHECK(draft.index == 2 && draft.text == "one");
    activate(2, "startup.2.trash");
    TEST_CHECK(commands == (StringList{"one", "two"}));

    auto body = parts::column(), footer = parts::row();
    bool submitted = false;
    startup::buildEditor(*body, *footer, draft, [&] { submitted = true; }, [] {});
    auto& input = child<Input>(*body, 1);
    auto& apply = child<Button>(*footer, 2);
    TEST_CHECK(input.value() == "one" && apply.enabled());
    input.selectAll();
    input.inputArea()->dispatchKey(XKB_KEY_space, ' ', 0, true);
    TEST_CHECK(!apply.enabled());
    input.inputArea()->dispatchKey('x', 'x', 0, true);
    input.inputArea()->dispatchKey(XKB_KEY_Return, '\r', 0, true);
    TEST_CHECK(apply.enabled() && draft.text == " x\n" && !submitted);
    apply.inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
    TEST_CHECK(submitted);
  }

  void dragDisplay() {
    Model model;
    model.setMonitors({
        {.name = "DP-1", .width = 1600, .height = 900, .position = DisplayPosition{0, 0}},
        {.name = "DP-2", .width = 1200, .height = 900, .position = DisplayPosition{1600, 0}},
    });
    int changes = 0;
    bool precise = false;
    std::optional<DisplayPosition> position;
    auto map = parts::displayMap(
        model, 608, true, [&] { ++changes; },
        {.precise = [&] { return precise; }, .onPosition = [&](auto value) { position = value; }}
    );
    auto& left = child<Button>(*map, 1);
    auto& right = child<Button>(*map, 2);
    auto* area = right.inputArea();
    const float dx = left.x() - right.x();
    const float dy = -right.height() - 4;
    const float top = right.y(), h = right.height(), w = right.width();
    const auto anchor = left.x();
    auto& guide = child<Box>(*map, 3);
    auto motion = [&](float x, float y) {
      area->dispatchMotion(12 + x - right.translateX(), 12 + y - right.translateY());
      TEST_CHECK(left.x() == anchor && left.y() == top && left.height() == h && left.translateX() == 0);
      TEST_CHECK(right.width() == w && right.height() == h);
      const float x2 = right.x() + right.translateX(), y2 = right.y() + right.translateY();
      TEST_CHECK(
          x2 + w <= left.x() || x2 >= left.x() + left.width() || y2 + h <= left.y() || y2 >= left.y() + left.height()
      );
      const float numberX = x2 + w / 2 + right.label()->translateX();
      const float numberY = y2 + h / 2 + right.label()->translateY();
      TEST_CHECK(numberX > 0 && numberX < map->width() && numberY > 0 && numberY < map->height());
      TEST_CHECK(guide.visible() && position);
      const float zoom = (h + 4) / 900;
      TEST_CHECK(std::abs(right.translateX() - static_cast<float>(position->x - 1600) * zoom) < .01F);
      TEST_CHECK(std::abs(right.translateY() - static_cast<float>(position->y) * zoom) < .01F);
    };
    TEST_CHECK(left.height() > map->height() * .65F);
    area->dispatchPress(12, 12, BTN_LEFT, true);
    motion(dx * .5F, dy * .2F);
    motion(dx, 0);
    TEST_CHECK((position == DisplayPosition{-1200, 0}));
    TEST_CHECK(guide.height() > guide.width() && guide.x() < left.x());
    motion(dx, dy);
    TEST_CHECK((position == DisplayPosition{0, -900}) && !model.displayDirty());
    TEST_CHECK(guide.width() > guide.height() && guide.y() < left.y());
    area->dispatchCancel();
    TEST_CHECK(!guide.visible() && right.translateX() == 0 && right.translateY() == 0);
    TEST_CHECK(changes == 0 && !position);

    // Shift bypasses the drag threshold and alignment magnets, even when pressed mid-drag.
    area->dispatchPress(12, 12, BTN_LEFT, true);
    motion(0, 5);
    TEST_CHECK((position == DisplayPosition{1600, 0}) && right.translateY() == 0);
    motion(0, 9);
    TEST_CHECK(position->y > 0);
    motion(0, 3);
    TEST_CHECK((position == DisplayPosition{1600, 0}));
    precise = true;
    motion(0, 4);
    TEST_CHECK((position == DisplayPosition{1600, 1}));
    motion(0, 5);
    TEST_CHECK((position == DisplayPosition{1600, 2}));
    precise = false;
    motion(0, 6);
    TEST_CHECK((position == DisplayPosition{1600, 0}) && right.translateY() == 0);
    area->dispatchCancel();
    precise = true;
    TEST_CHECK(!model.displayDirty());
    area->dispatchPress(12, 12, BTN_LEFT, true);
    motion(0, -1);
    area->dispatchPress(12, 11, BTN_LEFT, false);
    TEST_CHECK((model.displayLayout()[1].position == DisplayPosition{1600, -1}));
    model.discardDisplayDraft();
    precise = false;
    changes = 0;

    area->dispatchPress(12, 12, BTN_LEFT, true);
    area->dispatchMotion(12 + left.x() - right.x(), 12 - right.height() - 4 + left.y() - right.y());
    area->dispatchPress(-5, -5, BTN_LEFT, false);
    TEST_CHECK(changes == 1 && model.selectedDisplay() == 1);
    TEST_CHECK(right.height() < h && right.height() == left.height() && right.y() + right.height() <= left.y());
    TEST_CHECK((model.displayLayout()[1].position == DisplayPosition{0, -900}));
    TEST_CHECK(model.beginDisplayPreview());
    auto preview = parts::displayMap(model, 608, true, [&] { ++changes; });
    auto* locked = child<Button>(*preview, 2).inputArea();
    locked->dispatchPress(12, 12, BTN_LEFT, true);
    locked->dispatchMotion(12 - dx, 12 - dy);
    locked->dispatchPress(-5, -5, BTN_LEFT, false);
    model.keepDisplays();
    TEST_CHECK(changes == 1 && (model.displays().positions.at(1) == DisplayPosition{0, -900}));
  }

  void workspaceTiles() {
    Model model;
    int changes = 0;
    const auto build = [&](float width) { return parts::workspaceOutputs(model, width, [&] { ++changes; }); };
    const auto shows = [](this const auto& self, const Node& node, std::string_view text) -> bool {
      if (const auto* label = dynamic_cast<const Label*>(&node)) {
        return label->text() == text;
      }
      return std::ranges::any_of(node.children(), [&](const auto& item) { return self(*item, text); });
    };
    const auto wide = Style::fontSizeBody * 32;
    TEST_CHECK(shows(*build(wide), "No displays detected."));

    model.setMonitors({
        {.name = "DP-1",
         .defaults = {{"output.workspaces", std::string("Fixed count")}, {"output.workspaces.count", 5}}},
        {.name = "DP-2"},
    });
    auto tiles = build(wide);
    auto& row = child<Flex>(*tiles, 1);
    auto& first = child<ui::ActionItem>(row, 0);
    auto& second = child<ui::ActionItem>(row, 1);
    TEST_CHECK(shows(first, "DP-1") && shows(first, "Fixed count"));
    TEST_CHECK(shows(second, "DP-2") && shows(second, "Dynamic"));
    second.dispatchKey(XKB_KEY_space, 0, 0, true);
    TEST_CHECK(changes == 1 && model.workspaceOutput() == 1 && model.selectedDisplay() == 0);
    TEST_CHECK(model.get("output.workspaces") == Value{"Dynamic"});
    TEST_CHECK(model.set(setting("output.min_workspaces"), 3));

    auto narrow = build(Style::fontSizeBody * 16);
    TEST_CHECK(shows(child<Flex>(*narrow, 2), "DP-2"));
    child<ui::ActionItem>(child<Flex>(*narrow, 1), 0).dispatchKey(XKB_KEY_Return, 0, 0, true);
    TEST_CHECK(model.get("output.workspaces.count") == Value{5});
    TEST_CHECK(model.outputValueAt(setting("output.min_workspaces"), 1) == Value{3});

    TEST_CHECK(model.setDisplayEnabled(1, false));
    auto disabled = build(wide);
    auto& off = child<ui::ActionItem>(child<Flex>(*disabled, 1), 1);
    TEST_CHECK(shows(off, "Dynamic · Off"));
    off.dispatchKey(XKB_KEY_space, 0, 0, true);
    TEST_CHECK(model.workspaceOutput() == 1 && !model.displayEnabled(1));
  }

  void sliderValues() {
    Model model;
    model.setMonitors({{.name = "DP-1"}, {.name = "DP-2"}});
    model.selectMonitorScope("DP-1");
    const auto& thickness = setting("bar.thickness");
    auto thicknessControl = parts::sliderControl(model, thickness, true, [] {});
    auto& thicknessInput = child<Input>(*thicknessControl, 1);
    submit(thicknessInput, thicknessInput.value());
    TEST_CHECK(model.inherited(thickness) && !model.barsPending());
    submit(thicknessInput, "20");
    TEST_CHECK(!model.inherited(thickness) && model.get(thickness) == Value{20});

    const auto& field = setting("shell.material.outline_width");
    int commits = 0;
    auto row = parts::sliderControl(model, field, true, [] {}, [&] { ++commits; });
    auto& slider = child<Slider>(*row, 0);
    auto& input = child<Input>(*row, 1);
    submit(input, input.value());
    TEST_CHECK(commits == 0 && !model.changed(field));
    submit(input, "1.6");
    TEST_CHECK(!input.invalid() && input.value() == "1.5");
    TEST_CHECK(slider.value() == 15 && std::get<int>(model.get(field)) == 15);
    TEST_CHECK(commits == 1 && model.changed(field));
    for (const auto* bad : {"", "NaN", "5px", "-1", "21"}) {
      submit(input, bad);
      TEST_CHECK(input.invalid() && std::get<int>(model.get(field)) == 15 && commits == 1);
    }
    // Two half-notches should commit a single step and replace the invalid edit.
    const auto halfNotch = [&] {
      return slider.inputArea()->dispatchAxis(
          1, 1, WL_POINTER_AXIS_VERTICAL_SCROLL, WL_POINTER_AXIS_SOURCE_WHEEL, -7.5, 0, -60, -0.5F
      );
    };
    TEST_CHECK(halfNotch());
    TEST_CHECK(input.invalid() && slider.value() == 15 && commits == 1);
    TEST_CHECK(halfNotch());
    TEST_CHECK(!input.invalid() && input.value() == "2.0" && slider.value() == 20 && commits == 2);
    model.selectMonitorScope("");
    TEST_CHECK(model.get(thickness) == thickness.initial && model.get(field) == Value{20});
    auto opacity = parts::sliderControl(model, setting("shell.material.background_opacity"), true, [] {});
    auto& percent = child<Input>(*opacity, 1);
    TEST_CHECK(percent.value() == "100");
    submit(percent, "61");
    TEST_CHECK(model.get("shell.material.background_opacity") == Value{61});

    model.selectWidget("dock");
    const auto& zoom = setting("widget.dock.magnification_scale");
    auto magnification = parts::sliderControl(model, zoom, true, [] {});
    auto& scale = child<Input>(*magnification, 1);
    TEST_CHECK(scale.value() == "145");
    submit(scale, "175");
    TEST_CHECK(model.get(zoom) == Value{175});
    submit(scale, "205");
    TEST_CHECK(scale.invalid() && model.get(zoom) == Value{175});
  }

  void registeredSliders() {
    Model model;
    const auto& gap = setting("layout.gap");
    const auto& sensitivity = setting("input.mouse.sensitivity");
    TEST_CHECK(model.state.load(gap.id, 73, {}));
    TEST_CHECK(model.state.load(sensitivity.id, {}, 0.1234));
    auto gaps = parts::sliderControl(model, gap, true, [] {});
    auto speed = parts::sliderControl(model, sensitivity, true, [] {});
    auto& gapInput = child<Input>(*gaps, 1);
    auto& speedInput = child<Input>(*speed, 1);
    TEST_CHECK(gapInput.value() == "73" && speedInput.value() == "12");
    submit(gapInput, gapInput.value());
    submit(speedInput, speedInput.value());
    TEST_CHECK(!gapInput.invalid() && !speedInput.invalid());
    TEST_CHECK(!model.changed(gap) && model.get(gap) == Value{73});
    TEST_CHECK(model.state.find(sensitivity.id)->overrideValue == ConfigValue{0.1234});
    submit(gapInput, "40");
    submit(speedInput, "10");
    TEST_CHECK(model.state.find(gap.id)->overrideValue == ConfigValue{40});
    TEST_CHECK(model.state.find(sensitivity.id)->overrideValue == ConfigValue{0.1});
  }

  void toggles() {
    Model model;
    const auto choices = [&](const Setting& field) {
      return parts::toggleChoices(model, field, [&](StringList next) {
        TEST_CHECK(model.set(field, std::move(next)));
      });
    };
    const auto toggle = [](Flex& row, std::size_t index) {
      auto& item = child<Button>(row, index);
      item.inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
      return item.selected();
    };
    const auto& effects = setting("wallpaper.transition");
    auto transitions = choices(effects);
    TEST_CHECK(!toggle(*transitions, 0));
    TEST_CHECK(std::get<StringList>(model.get(effects)).front() == "Wipe");
    TEST_CHECK(toggle(*transitions, 0));
    TEST_CHECK(model.get(effects) == effects.initial);
  }

  void fonts() {
    Model model;
    model.selectWidget("clock");
    Input::setValidateKeyMatcher([](auto key, auto mods) { return !mods && KeySymbol::isEnter(key); });
    InputDispatcher input;
    Dialogs dialogs({input, [] {}, [] {}, [] {}});
    const auto apply = [&](const Setting& field) {
      return [&model, &field](const Value& next) { TEST_CHECK(model.set(field, next)); };
    };
    for (const auto* key : {"shell.font.family", "shell.font.monospace", "bar.font.family"}) {
      const auto& field = setting(key);
      TEST_CHECK(model.set(field, std::string("Unlisted Family")));
      const auto label = [&] {
        return std::string(parts::fontFamilyControl(dialogs, model, field, 240, true, apply(field))->label()->text());
      };
      TEST_CHECK(label() == "Unlisted Family");
      TEST_CHECK(model.set(field, std::string{}));
      TEST_CHECK(!field.scalar() || !model.changed(field));
      TEST_CHECK(label() == (field.inheritsFrom.empty() ? model.fontFamily(field) : "Inherit"));
    }
    const auto& mono = setting("shell.font.monospace");
    UiTestRenderer renderer;
    auto root = ui::box({.width = 740, .height = 640});
    auto control = parts::fontFamilyControl(dialogs, model, mono, 240, true, apply(mono));
    control->inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
    dialogs.sync(*root, renderer);
    TEST_CHECK(dialogs.visible() && input.focusedArea());
    if (const auto& families = ::text::installedFontFamilies(::text::FontRole::Monospace); !families.empty()) {
      input.focusedArea()->dispatchKey(XKB_KEY_Return, '\r', 0, true);
      TEST_CHECK(!dialogs.isOpen() && model.get(mono) == Value{families.front()});
    } else {
      dialogs.close();
    }
    dialogs.sync(*root, renderer);
    // A widget picker returns to its form, including when a filter found no results.
    bool closed = false;
    dialogs.open([&] {
      return Dialog{.title = "Widget", .content = FormContent{.fill = [](ScrollView&) {}}, .onClose = [&] {
                      closed = true;
                    }};
    });
    dialogs.sync(*root, renderer);
    const auto& local = setting("widget.clock.font.family");
    auto widgetFamily = parts::fontFamilyControl(dialogs, model, local, 240, true, apply(local));
    widgetFamily->inputArea()->dispatchKey(XKB_KEY_space, 0, 0, true);
    dialogs.sync(*root, renderer);
    TEST_CHECK(dialogs.visible() && input.focusedArea());
    for (int i = 0; i < 12; ++i) {
      input.focusedArea()->dispatchKey('z', 'z', 0, true);
    }
    dialogs.sync(*root, renderer);
    input.focusedArea()->dispatchKey(XKB_KEY_Return, '\r', 0, true);
    TEST_CHECK(dialogs.isOpen() && !closed && model.get(local) == Value{""});
    for (int i = 0; i < 12; ++i) {
      input.focusedArea()->dispatchKey(XKB_KEY_BackSpace, 0, 0, true);
    }
    dialogs.sync(*root, renderer);
    if (!::text::installedFontFamilies().empty()) {
      input.focusedArea()->dispatchKey(XKB_KEY_Return, '\r', 0, true);
      dialogs.sync(*root, renderer);
      TEST_CHECK(dialogs.isOpen() && !closed && model.get(local) == Value{::text::installedFontFamilies().front()});
    }
    dialogs.close();
    dialogs.sync(*root, renderer);
    TEST_CHECK(closed);
    const auto select = [&](const Setting& field) {
      return parts::fontWeightControl(model, field, 240, true, apply(field));
    };
    auto weight = select(setting("bar.font.weight"));
    TEST_CHECK(weight->selectedText() == "Medium");
    const auto& widgetWeight = setting("widget.clock.font.weight");
    auto widget = select(widgetWeight);
    TEST_CHECK(widget->selectedText() == weight->selectedText());
    widget->setSelectedIndex(0);
    TEST_CHECK(model.get(widgetWeight) != model.get("bar.font.weight"));
    model.resetField(widgetWeight);
    TEST_CHECK(model.get(widgetWeight) == model.get("bar.font.weight"));
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadSchemas();
  Model schema;
  desktop::loadWidgetCatalog(schema, desktop::Json::parse(R"([
    {"type":"dock","fields":[
      {"key":"magnification_scale","control":"double","default":1.45,"min":1,"max":2,"step":0.05}]},
    {"type":"clock","fields":[
      {"key":"font.family","control":"string","default":"","inherits_from_bar":true},
      {"key":"font.weight","control":"int","default":500,"inherits_from_bar":true}]}
  ])"));
  KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
    return !mods && KeySymbol::isEnterOrSpace(key);
  });
  windowStyle();
  widgetNames();
  displayExceptions();
  categoryNavigation();
  sectionNavigation();
  reorderChips();
  startupControls();
  environmentControls();
  reorderDrops();
  dragDisplay();
  workspaceTiles();
  sliderValues();
  registeredSliders();
  toggles();
  fonts();
}
