#include "core/application_identity.h"
#include "core/input/keybind_matcher.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "test_check.h"
#include "ui/ui_parts.h"

#include <cmath>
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
    const auto& radius = setting("bar.radius");
    auto corners = parts::sliderControl(model, radius, true, [] {});
    auto& radiusInput = child<Input>(*corners, 1);
    submit(radiusInput, radiusInput.value());
    TEST_CHECK(model.inherited(radius) && !model.barsPending());
    submit(radiusInput, "20");
    TEST_CHECK(!model.inherited(radius) && model.get(radius) == Value{20});

    const auto& field = setting("shell.material.outline_width");
    int commits = 0;
    auto row = parts::sliderControl(model, field, true, [] {}, [&] { ++commits; });
    auto& slider = child<Slider>(*row, 0);
    auto& input = child<Input>(*row, 1);
    TEST_CHECK(slider.width() == Style::sliderDefaultWidth);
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
    slider.setValue(20);
    TEST_CHECK(!input.invalid() && input.value() == "2.0");
    model.selectMonitorScope("");
    TEST_CHECK(model.get(radius) == radius.initial && model.get(field) == Value{20});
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
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return key == XKB_KEY_space && mods == 0;
    });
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
    const auto select = [&](const Setting& field) {
      return parts::fontControl(model, field, 240, true, [&](Value next) {
        TEST_CHECK(model.set(field, std::move(next)));
      });
    };
    TEST_CHECK(model.set(setting("shell.font.family"), std::string("Inter")));
    auto shell = select(setting("shell.font.family"));
    TEST_CHECK(shell->selectedText() == "Inter");
    shell->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("shell.font.family")).empty());
    TEST_CHECK(model.set(setting("bar.font.family"), std::string("Unavailable Family")));
    auto family = select(setting("bar.font.family"));
    TEST_CHECK(family->selectedText() == "Unavailable Family");
    family->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("bar.font.family")).empty());
    auto weight = select(setting("bar.font.weight"));
    TEST_CHECK(weight->selectedText() == "Medium");
    auto widget = select(setting("widget.common.font.weight"));
    TEST_CHECK(widget->selectedText() == "Inherit");
    widget->setSelectedIndex(1);
    TEST_CHECK(!std::get<std::string>(model.get("widget.common.font.weight")).empty());
    widget->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("widget.common.font.weight")).empty());
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  dragDisplay();
  workspaceTiles();
  sliderValues();
  registeredSliders();
  toggles();
  fonts();
}
