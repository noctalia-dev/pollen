#include "features/panels/panel_placer.h"

#include "catalog/panels.h"
#include "model/model.h"
#include "render/animation/animation_manager.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <vector>

namespace pollen {
  using namespace parts;

  namespace {
    constexpr std::string_view kAutomatic = "Automatic";
    constexpr float kHeight = 224;
    constexpr float kBar = 14, kGap = 7, kGlyph = 20;

    struct Area {
      float x = 0, y = 0, w = 0, h = 0;
      float right() const { return x + w; }
      float bottom() const { return y + h; }
      bool operator==(const Area&) const = default;
      bool overlaps(const Area& other) const {
        return x < other.right() && other.x < right() && y < other.bottom() && other.y < bottom();
      }
    };

    bool isVertical(std::string_view edge) { return edge == "Left" || edge == "Right"; }
    bool isFar(std::string_view edge) { return edge == "Bottom" || edge == "Right"; }

    // Where along the bar the widget that opens the panel sits, from 0 to 1.
    std::optional<float> widgetSpot(const Model& model, const SurfaceProfile& bar, std::string_view type) {
      constexpr std::array spots{0.12F, 0.5F, 0.88F};
      const auto& groups = bar.groupsAt("").groups;
      for (std::size_t i = 0; i < barSlots.size(); ++i) {
        for (const auto& name : std::get<StringList>(bar.base.at(std::string(barSlots[i].id)))) {
          const auto group = std::ranges::find(groups, name, &BarGroup::token);
          const auto opens = [&](const std::string& widget) { return model.widgetType(widget) == type; };
          if (group != groups.end() ? std::ranges::any_of(group->members, opens) : opens(name)) {
            return spots[i];
          }
        }
      }
      return {};
    }

    float screenAspect(const Model& model) {
      if (model.monitors().empty()) {
        return 16.F / 9.F;
      }
      const auto& monitor = model.monitors()[model.selectedDisplay()];
      return monitor.width > 0 && monitor.height > 0
          ? std::clamp(static_cast<float>(monitor.width) / static_cast<float>(monitor.height), 1.F, 3.6F)
          : 16.F / 9.F;
    }

    Button::ButtonPalette barPalette() {
      auto palette =
          Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::OnSurface, true);
      palette.selected = {
          .bg = colorSpecFromRole(ColorRole::PrimaryContainer),
          .border = colorSpecFromRole(ColorRole::Primary),
          .label = colorSpecFromRole(ColorRole::OnSurface)
      };
      return palette;
    }
  } // namespace

  class PanelScreen final : public Box {
  public:
    PanelScreen(
        const Model& model, const PanelInfo& panel, float width, float height, bool enabled,
        const std::function<void(const std::string&)>& choose
    )
        : m_model(model), m_panel(panel) {
      setSize(width, height);
      setStyleRadius(Style::radiusMd);
      setFill(colorSpecFromRole(ColorRole::Surface));
      setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
      setClipChildren(true);

      const auto target = [&](const std::string& value, std::string_view name) {
        auto button = ui::button({
            .enabled = enabled,
            .tooltip = std::string(name),
            .padding = 0,
            .styleRadius = Style::radiusSm,
            .onClick = [choose, value] { choose(value); },
        });
        button->setTabStop(true);
        button->setZIndex(3);
        return place(*this, std::move(button), 0, 0);
      };
      std::optional<float> spot;
      for (const auto& bar : model.bars()) {
        if (!std::get<bool>(bar.base.at("bar.enabled"))) {
          continue;
        }
        const auto& edge = std::get<std::string>(bar.base.at("bar.position"));
        auto strip = std::ranges::find(m_bars, edge, &Strip::edge);
        if (strip == m_bars.end()) {
          auto* button = target(std::string(kAutomatic), i18n::tr("settings.panels.on-bar"));
          button->setCustomPalette(barPalette());
          button->inputArea()->setTabFocusKey("panel-spot-bar-" + edge);
          m_bars.push_back({edge, std::get<bool>(bar.base.at("bar.fit_content")), button});
          strip = std::prev(m_bars.end());
        }
        // The panel follows the first bar that shows its widget, or else the first bar.
        if (!spot && (spot = widgetSpot(model, bar, panel.widget))) {
          m_host = static_cast<std::size_t>(strip - m_bars.begin());
        }
      }
      m_widget = spot.value_or(0.88F);
      for (std::size_t i = 0; i < m_bars.size(); ++i) {
        // Other bars only show where they are. The panel would not open from them.
        if (i != m_host) {
          m_bars[i].button->setHitTestVisible(false);
          m_bars[i].button->setTabStop(false);
        }
      }
      for (const auto& position : setting(panel.position()).choices) {
        if (position != kAutomatic) {
          auto* button = target(position, optionLabel(position));
          button->inputArea()->setTabFocusKey("panel-spot-" + position);
          m_spots.push_back({position, button});
        }
      }
      for (const auto& strip : m_bars) {
        fit(*strip.button, body(strip));
        // A full bar fills the screen's corners. A short one stands on the edge with its free corners rounded.
        const float outer = strip.fitted ? 0 : Style::radiusMd, inner = Style::radiusMd - outer;
        const auto at = [&](std::string_view side, std::string_view end) {
          return strip.edge == side || strip.edge == end ? outer : inner;
        };
        strip.button->setStyleRadii(
            {at("Top", "Left"), at("Top", "Right"), at("Bottom", "Right"), at("Bottom", "Left")}
        );
      }
      m_home = addPanel(ColorRole::PrimaryContainer, 1);
      m_click = addPanel(ColorRole::SecondaryContainer, 2);
      m_home.caption->setText(i18n::tr("settings.panels.shortcut"));
      m_click.caption->setText(i18n::tr("settings.panels.click"));
      m_click.glyph->setGlyph("pointer");
      refresh(false);
    }

    void refresh(bool animate) {
      const bool attached = selected(m_model, m_panel.placement()) == "Attached";
      const auto position = selected(m_model, m_panel.position());
      const bool nearClick = pollen::parts::enabled(m_model, m_panel.nearClick());
      const bool onBar = followsBar(position, attached);

      for (std::size_t i = 0; i < m_bars.size(); ++i) {
        m_bars[i].button->setSelected(onBar && i == m_host);
      }

      const auto home = placed(position, attached);
      const auto click = m_bars.empty() ? home : besideBar(attached, m_widget);
      m_home.box->setRadii(home.radii);
      m_click.box->setRadii(click.radii);
      // One panel is enough when both ways to open it lead to the same place.
      const bool showClick = nearClick && home.area != click.area;
      m_home.glyph->setGlyph(showClick ? "keyboard" : m_panel.icon);
      m_home.caption->setVisible(showClick);
      if (showClick && !m_click.box->visible()) {
        m_click.target = m_home.area; // Slides out of the panel it belongs to.
        m_click.advance(SpringStep::snap());
      }
      m_click.box->setVisible(showClick);

      for (const auto& [value, button] : m_spots) {
        // An attached panel has no edge to join in the center.
        button->setVisible(value != "Center" || !attached);
        const auto at = placed(value, attached).area;
        constexpr float w = 28, h = 18;
        const Area spot{at.x + (at.w - w) / 2, at.y + (at.h - h) / 2, w, h};
        fit(*button, spot);
        // A spot under a panel gives way to its icon but keeps its focus ring.
        const bool covered = spot.overlaps(home.area) || (showClick && spot.overlaps(click.area));
        // Filled, so it shows without button borders.
        button->setCustomPalette(
            covered
                ? Button::defaultPalette(ButtonVariant::Ghost)
                : Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::OnSurface, true)
        );
      }

      if (animationManager()) {
        animationManager()->cancelForOwner(this);
      }
      m_home.target = home.area;
      m_click.target = click.area;
      auto advance = [this](const SpringStep& step) {
        const bool homeDone = m_home.advance(step);
        const bool clickDone = m_click.advance(step);
        return homeDone && clickDone;
      };
      if (!animate || !animationManager()) {
        advance(SpringStep::snap());
        return;
      }
      animationManager()->animateSprings({kLayoutSpring.stiffness, 0.05}, advance, {}, this);
    }

  private:
    struct Strip {
      std::string edge;
      bool fitted; // Only as long as its widgets.
      Button* button;
    };
    struct Spot {
      std::string position;
      Button* button;
    };
    struct Panel {
      Box* box = nullptr;
      Glyph* glyph = nullptr;
      Label* caption = nullptr;
      Area area, target;
      SpringState x, y, w, h;

      bool advance(const SpringStep& step) {
        bool done = step.advance(x, target.x);
        done &= step.advance(y, target.y);
        done &= step.advance(w, target.w);
        done &= step.advance(h, target.h);
        moveTo(
            {static_cast<float>(x.value), static_cast<float>(y.value), static_cast<float>(w.value),
             static_cast<float>(h.value)}
        );
        return done;
      }

      void moveTo(const Area& to) {
        area = to;
        box->setPosition(to.x, to.y);
        box->setSize(to.w, to.h);
      }
    };
    struct Placed {
      Area area;
      Radii radii;
    };

    static void fit(Button& button, const Area& area) {
      button.setMaxWidth(area.w);
      button.setControlHeight(area.h);
      button.setSize(area.w, area.h);
      button.setPosition(area.x, area.y);
    }

    Panel addPanel(ColorRole fill, int z) {
      auto shape = box(fill, 0, 0);
      shape->setBorder(colorSpecFromRole(ColorRole::Primary), Style::borderWidth);
      shape->setHitTestVisible(false);
      shape->setZIndex(z);
      const auto size = sized();
      auto content = column(Style::spaceXs);
      content->setAlign(FlexAlign::Center);
      content->setJustify(FlexJustify::Center);
      content->setMinWidth(size.w);
      content->setMinHeight(size.h);
      auto glyph = icon(m_panel.icon, kGlyph, ColorRole::OnSurface);
      auto caption = text("", Style::fontSizeCaption);
      caption->setMaxWidth(size.w - 2 * Style::spaceXs);
      caption->setEllipsize(TextEllipsize::End);
      Panel panel{.glyph = glyph.get(), .caption = caption.get()};
      content->addChild(std::move(glyph));
      content->addChild(std::move(caption));
      place(*shape, std::move(content), 0, 0);
      panel.box = place(*this, std::move(shape), 0, 0);
      return panel;
    }

    Area body(const Strip& bar) const {
      const bool vertical = isVertical(bar.edge);
      const float along = vertical ? height() : width();
      const float length = bar.fitted ? along * .36F : along;
      const float start = (along - length) / 2;
      const float across = isFar(bar.edge) ? (vertical ? width() : height()) - kBar : 0;
      return vertical ? Area{across, start, kBar, length} : Area{start, across, length, kBar};
    }

    bool followsBar(std::string_view position, bool attached) const {
      return position == kAutomatic || (attached && position == "Center");
    }

    Area sized() const { return {0, 0, height() * .45F, height() * .3F}; }

    static Radii corners(const Area& area, bool left, bool top, bool right, bool bottom) {
      const float r = std::min(Style::scaledRadiusMd(), area.h / 3);
      return {left || top ? 0 : r, right || top ? 0 : r, right || bottom ? 0 : r, left || bottom ? 0 : r};
    }

    // The panel the host bar opens, centered on `at` along the bar.
    Placed besideBar(bool attached, float at) const {
      const auto& bar = m_bars[m_host];
      const auto strip = body(bar);
      const bool vertical = isVertical(bar.edge), far = isFar(bar.edge);
      const float gap = attached ? 0 : kGap;
      auto area = sized();
      if (vertical) {
        area.x = far ? strip.x - gap - area.w : strip.right() + gap;
        area.y = std::clamp(strip.y + strip.h * at - area.h / 2, kGap, height() - kGap - area.h);
      } else {
        area.x = std::clamp(strip.x + strip.w * at - area.w / 2, kGap, width() - kGap - area.w);
        area.y = far ? strip.y - gap - area.h : strip.bottom() + gap;
      }
      const auto joins = [&](std::string_view edge) { return attached && bar.edge == edge; };
      return {area, corners(area, joins("Left"), joins("Top"), joins("Right"), joins("Bottom"))};
    }

    Placed placed(std::string_view position, bool attached) const {
      auto area = sized();
      const bool follows = followsBar(position, attached);
      if (follows && !m_bars.empty()) {
        return besideBar(attached, .5F);
      }
      const bool top = position.starts_with("Top") || (follows && !attached);
      const bool bottom = position.starts_with("Bottom");
      const bool left = position.ends_with("left"), right = position.ends_with("right");
      // An attached panel ignores a short bar unless it runs into it. A floating one stays clear of all bars.
      const auto inset = [&](std::string_view edge) {
        const bool barred = std::ranges::any_of(m_bars, [&](const Strip& bar) {
          return bar.edge == edge && !(attached && bar.fitted);
        });
        return (barred ? kBar : 0) + (attached ? 0 : kGap);
      };
      area.x = left ? inset("Left") : right ? width() - inset("Right") - area.w : (width() - area.w) / 2;
      area.y = top ? inset("Top") : bottom ? height() - inset("Bottom") - area.h : (height() - area.h) / 2;
      return {area, attached ? corners(area, left, top, right, bottom) : corners(area, false, false, false, false)};
    }

    const Model& m_model;
    const PanelInfo& m_panel;
    std::vector<Strip> m_bars;
    std::vector<Spot> m_spots;
    std::size_t m_host = 0;
    float m_widget = 0;
    Panel m_home, m_click;
  };

  PanelPlacer::PanelPlacer(PageHost page, SettingControls& controls) : m_page(std::move(page)), m_controls(controls) {}

  void PanelPlacer::add(Flex& content) {
    const auto& highlight = m_page.navigation.highlight();
    const auto* const linked = std::ranges::find_if(panelInfos, [&](const PanelInfo& panel) {
      return highlight == panel.placement() || highlight == panel.position() || highlight == panel.nearClick();
    });
    if (linked != panelInfos.end()) {
      m_panel = static_cast<std::size_t>(linked - panelInfos.begin());
    }
    const auto& panel = panelInfos.at(m_panel);
    const auto& position = setting(panel.position());
    auto& group = optionGroup(content, i18n::tr("settings.panels.title"), i18n::tr("settings.panels.hint"));
    const float width = m_page.layout.width - 2 * (Style::spaceMd + 3);

    auto picture = column(Style::spaceMd);
    picture->setPadding(Style::spaceMd);
    picture->setAlign(FlexAlign::Center);
    const auto pick = [this](std::size_t index) {
      m_panel = index;
      m_page.navigation.clearHighlight();
      m_page.requestBody(true);
    };
    std::vector<ui::SegmentedOption> tabs;
    StringList names;
    for (const auto& info : panelInfos) {
      names.push_back(i18n::tr("settings.navigation.groups." + std::string(info.group)));
      tabs.push_back({.label = names.back()});
    }
    auto segments = ui::segmented({
        .options = std::move(tabs),
        .selectedIndex = m_panel,
        .fontSize = Style::fontSizeCaption,
        .compact = true,
        .onChange = pick,
        .configure = [](Segmented& control) { control.focusArea()->setTabFocusKey("panel-choice"); },
    });
    if (segments->measure(m_page.renderer(), LayoutConstraints::unconstrained()).width <= width) {
      picture->addChild(std::move(segments));
    } else {
      picture->addChild(
          ui::select({
              .options = std::move(names),
              .selectedIndex = m_panel,
              .width = std::min(width, 280.F),
              .height = Style::controlHeight,
              .onSelectionChanged = [pick](std::size_t index, std::string_view) { pick(index); },
          })
      );
    }
    if (m_page.model.supported(position)) {
      const float w = std::min(width, kHeight * screenAspect(m_page.model));
      auto screen = std::make_unique<PanelScreen>(
          m_page.model, panel, w, std::min(kHeight, w / screenAspect(m_page.model)),
          m_controls.controlEnabled(position), [this, &position](const std::string& value) {
            m_page.navigation.clearHighlight();
            m_controls.change(position, value);
          }
      );
      m_screen = screen.get();
      if (highlight == position.id) {
        m_page.layout.highlight = screen.get();
      }
      picture->addChild(std::move(screen));
    }
    group.addChild(std::move(picture));
    if (!m_page.model.supported(position)) {
      group.addChild(m_controls.settingRow(position));
    }
    group.addChild(m_controls.settingRow(setting(panel.placement())));
    group.addChild(m_controls.settingRow(setting(panel.nearClick())));
  }

  void PanelPlacer::redraw() {
    if (m_screen) {
      m_screen->refresh(true);
    }
  }
} // namespace pollen
