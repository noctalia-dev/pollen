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

  void sliderValues() {
    Model model;
    const auto& field = setting("bar.border_width");
    TEST_CHECK(model.addMonitorOverride("DP-1"));
    int commits = 0;
    auto row = parts::sliderControl(model, field, nullptr, true, [] {}, [&] { ++commits; });
    auto& slider = child<Slider>(*row, 0);
    auto& input = child<Input>(*row, 1);
    TEST_CHECK(slider.width() == Style::sliderDefaultWidth);
    submit(input, input.value());
    TEST_CHECK(commits == 0 && model.inherited(field));
    submit(input, "1.6");
    TEST_CHECK(!input.invalid() && input.value() == "1.5");
    TEST_CHECK(slider.value() == 15 && std::get<int>(model.get(field)) == 15);
    TEST_CHECK(commits == 1 && !model.inherited(field));
    for (const auto* bad : {"", "NaN", "5px", "-1", "21"}) {
      submit(input, bad);
      TEST_CHECK(input.invalid() && std::get<int>(model.get(field)) == 15 && commits == 1);
    }
    slider.setValue(20);
    TEST_CHECK(!input.invalid() && input.value() == "2.0");
    model.selectMonitorScope("");
    TEST_CHECK(std::get<int>(model.get(field)) == 0);
    auto opacity = parts::sliderControl(model, setting("bar.background_opacity"), nullptr, true, [] {});
    auto& percent = child<Input>(*opacity, 1);
    TEST_CHECK(percent.value() == "100");
    submit(percent, "82");
    TEST_CHECK(std::get<int>(model.get("bar.background_opacity")) == 82);

    model.selectWidget("dock");
    const auto& zoom = setting("widget.dock.magnification_scale");
    auto magnification = parts::sliderControl(model, zoom, nullptr, true, [] {});
    auto& scale = child<Input>(*magnification, 1);
    TEST_CHECK(scale.value() == "145");
    submit(scale, "175");
    TEST_CHECK(model.get(zoom) == Value{175});
    submit(scale, "205");
    TEST_CHECK(scale.invalid() && model.get(zoom) == Value{175});
  }

  void thresholds() {
    Model model;
    const auto& low = setting("system.monitor.cpu_usage_activity_threshold");
    const auto& high = setting("system.monitor.cpu_usage_critical_threshold");
    int commits = 0;
    auto row = parts::sliderControl(model, low, &high, true, [] {}, [&] { ++commits; });
    auto& slider = child<RangeSlider>(*row, 0);
    auto& activity = child<Input>(*row, 1);
    auto& critical = child<Input>(*row, 3);
    submit(activity, "95");
    TEST_CHECK(activity.value() == "90" && model.get(low) == model.get(high));
    slider.setLowValue(25);
    submit(critical, "20");
    TEST_CHECK(critical.value() == "25" && std::get<int>(model.get(high)) == 25);
    TEST_CHECK(commits == 2);
    dynamic_cast<InputArea&>(*slider.children().back()).dispatchKey(XKB_KEY_Home, 0, 0, true);
    TEST_CHECK(commits == 3 && std::get<int>(model.get(low)) == 0);
  }

  void registeredSliders() {
    Model model;
    const auto& gap = setting("layout.gap");
    const auto& sensitivity = setting("input.mouse.sensitivity");
    TEST_CHECK(model.state.load(gap.id, 73, {}));
    TEST_CHECK(model.state.load(sensitivity.id, {}, 0.1234));
    auto gaps = parts::sliderControl(model, gap, nullptr, true, [] {});
    auto speed = parts::sliderControl(model, sensitivity, nullptr, true, [] {});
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

  void checkboxes() {
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return key == XKB_KEY_space && mods == 0;
    });
    Model model;
    const auto choices = [&](const Setting& field) {
      return parts::checkChoices(model, field, [&](StringList next) { TEST_CHECK(model.set(field, std::move(next))); });
    };
    const auto toggle = [](Flex& row, std::size_t index) {
      auto& box = child<Checkbox>(child<Flex>(row, index), 0);
      dynamic_cast<InputArea&>(*box.children().back()).dispatchKey(XKB_KEY_space, 0, 0, true);
      return box.checked();
    };
    const auto& tabs = setting("control_center.hidden_tabs");
    auto visible = choices(tabs);
    TEST_CHECK(!toggle(*visible, 1));
    TEST_CHECK(!toggle(*visible, 0));
    TEST_CHECK(std::get<StringList>(model.get(tabs)) == StringList({"Audio", "Network"}));
    TEST_CHECK(toggle(*visible, 1));
    TEST_CHECK(std::get<StringList>(model.get(tabs)) == StringList{"Audio"});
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
    TEST_CHECK(model.set(setting("shell.font_family"), std::string("Inter")));
    auto shell = select(setting("shell.font_family"));
    TEST_CHECK(shell->selectedText() == "Inter");
    shell->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("shell.font_family")).empty());
    TEST_CHECK(model.set(setting("bar.font_family"), std::string("Unavailable Family")));
    auto family = select(setting("bar.font_family"));
    TEST_CHECK(family->selectedText() == "Unavailable Family");
    family->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("bar.font_family")).empty());
    auto weight = select(setting("bar.font_weight"));
    TEST_CHECK(weight->selectedText() == "Medium");
    auto widget = select(setting("widget.common.font_weight"));
    TEST_CHECK(widget->selectedText() == "Inherit");
    widget->setSelectedIndex(1);
    TEST_CHECK(!std::get<std::string>(model.get("widget.common.font_weight")).empty());
    widget->setSelectedIndex(0);
    TEST_CHECK(std::get<std::string>(model.get("widget.common.font_weight")).empty());
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  dragDisplay();
  sliderValues();
  registeredSliders();
  thresholds();
  checkboxes();
  fonts();
}
