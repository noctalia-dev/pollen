#include "shell/panel/panel_placement.h"

#include "shell/bar/bar_reserved_zone.h"
#include "shell/bar/widget_scope.h"
#include "shell/wayland/layer_surface.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <tuple>
#include <utility>
#include <vector>

namespace panel_placement {
  namespace {
    constexpr int kPadding = static_cast<int>(Style::spaceSm);

    struct Span {
      int start = 0;
      int end = 0;

      int size() const { return end - start; }
      Span inset(int by) const { return {start + by, end - by}; }
      Span within(Span other) const { return {std::max(start, other.start), std::min(end, other.end)}; }
      bool overlaps(Span other) const { return start < other.end && other.start < end; }
      int place(int size, Align align) const {
        return align == Align::Start ? start : align == Align::End ? end - size : start + (end - start - size) / 2;
      }
      int clamp(int at, int size) const { return std::clamp(at, start, std::max(start, end - size)); }
    };

    struct Area {
      Span x;
      Span y;
    };

    bool isVertical(std::string_view edge) { return edge == "left" || edge == "right"; }
    bool isFar(std::string_view edge) { return edge == "right" || edge == "bottom"; }

    struct Layout {
      std::vector<Area> bodies;
      Area usable;
    };

    // Reproduces layer-shell: surfaces that reserve space go first, each inside what the previous ones left.
    // An attached panel reveals its host and promotes an auto layer, so the host is laid out that way.
    Layout arrange(std::span<const BarSlot> bars, const BarSlot* host, Area output) {
      Layout layout{.bodies = std::vector<Area>(bars.size()), .usable = output};
      for (const bool reserving : {true, false}) {
        for (const auto layer : {LayerShellLayer::Overlay, LayerShellLayer::Top}) {
          for (std::size_t i = 0; i < bars.size(); ++i) {
            const auto& bar = bars[i];
            const auto& config = *bar.config;
            const bool isHost = &bar == host;
            const auto barLayer = isHost && config.layer == "auto" ? LayerShellLayer::Overlay : bar.layer;
            if (barLayer != layer || (isHost ? config.reserveSpace : bar.reserves) != reserving) {
              continue;
            }
            const bool vertical = isVertical(config.position);
            const bool far = isFar(config.position);
            Span& across = vertical ? layout.usable.x : layout.usable.y;
            Span along = (vertical ? layout.usable.y : layout.usable.x).inset(std::max(0, config.marginEnds.px()));
            if (config.fitContent) {
              const int length = std::min(bar.length, along.size());
              along.start = along.place(length, Align::Center);
              along.end = along.start + length;
            }
            const int edge = std::max(0, config.marginEdge);
            const int near = far ? across.end - edge - config.bodyThickness() : across.start + edge;
            const Span thick{near, near + config.bodyThickness()};
            layout.bodies[i] = vertical ? Area{thick, along} : Area{along, thick};
            if (reserving) {
              (far ? across.end : across.start) += (far ? -1 : 1) * reservedBarEdgeDistance(config);
            }
          }
        }
      }
      return layout;
    }

    // Bars stacked on one edge share it. A panel opens from the one nearest the desktop.
    std::size_t innermost(std::span<const BarSlot> bars, const BarSlot& host) {
      auto result = static_cast<std::size_t>(&host - bars.data());
      if (host.reserves) {
        for (auto i = result + 1; i < bars.size(); ++i) {
          const auto& bar = bars[i];
          if (bar.joinable
              && bar.reserves
              && bar.layer == host.layer
              && !bar.config->fitContent
              && bar.config->position == host.config->position) {
            result = i;
          }
        }
      }
      return result;
    }

    // Corner radii at the two ends of the bar's inward side.
    std::pair<int, int> inwardRadii(const BarConfig& bar) {
      if (bar.position == "left") {
        return {bar.radiusTopRight, bar.radiusBottomRight};
      }
      if (bar.position == "right") {
        return {bar.radiusTopLeft, bar.radiusBottomLeft};
      }
      if (bar.position == "bottom") {
        return {bar.radiusTopLeft, bar.radiusTopRight};
      }
      return {bar.radiusBottomLeft, bar.radiusBottomRight};
    }

    int fit(int size, int room) { return std::max(1, std::min(size, room)); }

    // Match the widget type even when the instance has been renamed or grouped.
    bool showsWidget(
        const BarConfig& bar, const std::unordered_map<std::string, WidgetConfig>& widgets, std::string_view type
    ) {
      return pollen::desktop::bar::anyWidget(bar, [&](const std::string& name) {
        const auto it = widgets.find(name);
        const auto* widget = it == widgets.end() ? nullptr : &it->second;
        if ((widget && !widget->type.empty() ? widget->type : name) != type) {
          return false;
        }
        const auto local = bar.widgetOverrides.find(name);
        return local != bar.widgetOverrides.end() && local->second.hasSetting("enabled")
            ? local->second.getBool("enabled", true)
            : !widget || widget->getBool("enabled", true);
      });
    }

    class Resolver {
    public:
      Resolver(const Request& request, std::span<const BarSlot> bars)
          : m_request(request), m_bars(bars), m_output{{0, request.outputWidth}, {0, request.outputHeight}},
            m_inner{m_output.x.inset(request.frame), m_output.y.inset(request.frame)},
            m_attached(request.placement == PanelPlacement::Attached) {
        const std::string_view position = request.position;
        if (position.ends_with("left") || position.ends_with("right")) {
          m_sideEdge = position.ends_with("left") ? "left" : "right";
          m_alignX = position.ends_with("left") ? Align::Start : Align::End;
        }
        if (position.starts_with("top") || position.starts_with("bottom")) {
          m_mainEdge = position.starts_with("top") ? "top" : "bottom";
          m_alignY = position.starts_with("top") ? Align::Start : Align::End;
        }
        const auto source = std::ranges::find_if(bars, [&](const BarSlot& bar) {
          return bar.joinable && bar.config->name == request.sourceBar;
        });
        m_opener = source != bars.end() ? &*source : nullptr;
        m_followsClick = m_opener && request.anchor;
        m_pinned = !m_followsClick && (!m_sideEdge.empty() || !m_mainEdge.empty());
      }

      Placement run() const {
        if (!m_attached) {
          return m_pinned || (m_request.position == "center" && !m_followsClick) ? onScreen() : byEdge(m_opener);
        }
        if (!m_pinned) {
          return m_opener ? byEdge(m_opener) : onScreen();
        }
        if (const auto* host = barAtPosition()) {
          return byEdge(host);
        }
        const auto placed = byEdge(nullptr);
        const auto* covered = fittedBarUnder(placed.rect);
        return covered ? byEdge(covered) : placed;
      }

    private:
      // A corner touches two edges. Prefer the bar that opened the panel, then the top or bottom one.
      const BarSlot* barAtPosition() const {
        const auto spans = [](const BarSlot& bar, std::string_view edge) {
          return bar.joinable && !bar.config->fitContent && bar.config->position == edge;
        };
        if (m_opener && (spans(*m_opener, m_mainEdge) || spans(*m_opener, m_sideEdge))) {
          return m_opener;
        }
        for (const auto edge : {m_mainEdge, m_sideEdge}) {
          const auto it = std::ranges::find_if(m_bars, [&](const BarSlot& bar) { return spans(bar, edge); });
          if (it != m_bars.end()) {
            return &*it;
          }
        }
        return nullptr;
      }

      // A short bar leaves its corners free. A panel too wide for the corner opens from the bar instead of covering it.
      const BarSlot* fittedBarUnder(const InputRect& rect) const {
        const auto bodies = arrange(m_bars, nullptr, m_output).bodies;
        const int reach = static_cast<int>(std::ceil(m_request.radius));
        const Area panel{
            Span{rect.x, rect.x + rect.width}.inset(-reach), Span{rect.y, rect.y + rect.height}.inset(-reach)
        };
        for (std::size_t i = 0; i < m_bars.size(); ++i) {
          const auto& edge = m_bars[i].config->position;
          if (m_bars[i].joinable
              && (edge == m_mainEdge || edge == m_sideEdge)
              && panel.x.overlaps(bodies[i].x)
              && panel.y.overlaps(bodies[i].y)) {
            return &m_bars[i];
          }
        }
        return nullptr;
      }

      Placement onScreen() const {
        const auto usable = arrange(m_bars, nullptr, m_output).usable;
        Placement result;
        if (m_pinned) {
          result.alignX = m_alignX;
          result.alignY = m_alignY;
        }
        // The center of the screen does not move with bars, unless a filled axis has to stop at them.
        const bool absolute = !m_pinned && !m_request.fillWidth && !m_request.fillHeight;
        const auto axis = [&](Span room, int size, Align align) {
          const int gap = align == Align::Center ? kPadding : m_request.gap;
          const int length = fit(size, room.size() - gap - kPadding);
          return std::pair{(align == Align::Center ? room : room.inset(gap)).place(length, align), length};
        };
        const Area room = m_pinned ? Area{usable.x.within(m_inner.x), usable.y.within(m_inner.y)} : m_inner;
        std::tie(result.rect.x, result.rect.width) = axis(room.x, m_request.width, result.alignX);
        std::tie(result.rect.y, result.rect.height) = axis(room.y, m_request.height, result.alignY);
        return finish(result, usable, absolute);
      }

      Placement byEdge(const BarSlot* host) const {
        const auto layout = arrange(m_bars, m_attached ? host : nullptr, m_output);
        const Area free{layout.usable.x.within(m_inner.x), layout.usable.y.within(m_inner.y)};
        const std::string_view edge = host ? std::string_view(host->config->position)
            : !m_pinned                    ? "top"
            : m_mainEdge.empty()           ? m_sideEdge
                                           : m_mainEdge;
        const bool vertical = isVertical(edge);
        const bool far = isFar(edge);
        const auto main = vertical ? &Area::x : &Area::y;
        const auto cross = vertical ? &Area::y : &Area::x;
        const Align align = m_pinned ? (vertical ? m_alignY : m_alignX) : Align::Center;

        const Span start = (m_attached || host ? m_inner : free).*main;
        int line = far ? start.end : start.start;
        Span over = free.*cross;
        Span range = (align == Align::Center ? free : m_inner).*cross;
        if (!m_attached) {
          range = range.inset(kPadding);
        }
        const Span limit = range;
        bool joinsBar = false;
        if (host) {
          const auto index = innermost(m_bars, *host);
          const auto& body = layout.bodies[index];
          const int side = far ? (body.*main).start : (body.*main).end;
          // A bar thinner than the frame has no edge of its own to open from.
          joinsBar = far ? side < line : side > line;
          line = far ? std::min(line, side) : std::max(line, side);
          over = body.*cross;
          if (m_attached && !host->config->fitContent) {
            // Leave the bar's own corner and the panel's flare clear at each end.
            const auto [first, last] = inwardRadii(*m_bars[index].config);
            range = {
                over.start
                    + static_cast<int>(std::ceil(Style::scaledRadius(static_cast<float>(first)) + m_request.radius)),
                over.end - static_cast<int>(std::ceil(Style::scaledRadius(static_cast<float>(last)) + m_request.radius))
            };
          }
        }

        const int gap = m_attached ? 0 : m_request.gap;
        const int near = far ? line - gap : line + gap;
        const int room = (far ? near - (free.*main).start : (free.*main).end - near) - kPadding;
        const int depth = fit(vertical ? m_request.width : m_request.height, room);
        const int length =
            fit(vertical ? m_request.height : m_request.width,
                std::min(limit.size(), (m_inner.*cross).inset(kPadding).size()));
        const int nearCorner = far ? near - depth : near;
        int along = over.place(length, Align::Center);
        std::optional<float> click;
        if (m_request.anchor && !m_pinned) {
          click = vertical ? m_request.anchor->y : m_request.anchor->x;
        }
        if (range.size() >= length) {
          if (click) {
            along = static_cast<int>(std::lround(*click - static_cast<float>(length) * 0.5F));
          } else if (align != Align::Center) {
            along = range.place(length, align);
          }
          along = range.clamp(along, length);
        }
        along = limit.clamp(along, length);

        Snap snap;
        if (m_attached && host) {
          // Only where the bar runs on into the screen frame or display edge. The clearance kept above always closes.
          const Span wall = m_inner.*cross;
          const auto reach = [&](int clearance) {
            return std::max(static_cast<float>(clearance + 1), 2.0F * m_request.radius);
          };
          if (limit.start == wall.start && over.start <= wall.start) {
            snap.start = reach(range.start - limit.start);
          }
          if (limit.end == wall.end && over.end >= wall.end) {
            snap.end = reach(limit.end - range.end);
          }
          const int slack = limit.size() - length;
          const int offset =
              static_cast<int>(snap.apply(static_cast<float>(along - limit.start), static_cast<float>(slack)));
          along = limit.start + offset;
          if (offset != 0) {
            snap.start = 0.0F;
          }
          if (offset != slack) {
            snap.end = 0.0F;
          }
        }

        Placement result;
        result.rect =
            vertical ? InputRect{nearCorner, along, depth, length} : InputRect{along, nearCorner, length, depth};
        (vertical ? result.alignX : result.alignY) = far ? Align::End : Align::Start;
        (vertical ? result.alignY : result.alignX) = align;
        (vertical ? result.clickY : result.clickX) = click;
        (vertical ? result.snapY : result.snapX) = snap;
        if (m_attached) {
          result.edge = edge;
          if (joinsBar) {
            result.hostBar = host->config->name;
          }
        }
        // Beside a short bar the panel reaches into the strip that bar reserves, so it measures from the display edge.
        return finish(result, layout.usable, m_attached && !joinsBar);
      }

      Placement finish(Placement result, Area usable, bool absolute) const {
        auto& rect = result.rect;
        if (m_request.fillWidth && !m_attached) {
          const Span x = usable.x.within(m_inner.x).inset(kPadding);
          rect.x = x.start;
          rect.width = std::max(1, x.size());
        }
        if (m_request.fillHeight && !m_attached) {
          const Span y = usable.y.within(m_inner.y).inset(kPadding);
          rect.y = y.start;
          rect.height = std::max(1, y.size());
        }
        const Area base = absolute ? m_output : usable;
        result.exclusiveZone = absolute ? -1 : 0;
        if (result.alignX != Align::End || (m_request.fillWidth && !m_attached)) {
          result.anchor |= LayerShellAnchor::Left;
          result.marginLeft = rect.x - base.x.start;
        }
        if (result.alignX == Align::End || (m_request.fillWidth && !m_attached)) {
          result.anchor |= LayerShellAnchor::Right;
          result.marginRight = base.x.end - rect.x - rect.width;
        }
        if (result.alignY != Align::End || (m_request.fillHeight && !m_attached)) {
          result.anchor |= LayerShellAnchor::Top;
          result.marginTop = rect.y - base.y.start;
        }
        if (result.alignY == Align::End || (m_request.fillHeight && !m_attached)) {
          result.anchor |= LayerShellAnchor::Bottom;
          result.marginBottom = base.y.end - rect.y - rect.height;
        }
        return result;
      }

      const Request& m_request;
      std::span<const BarSlot> m_bars;
      Area m_output;
      Area m_inner; // inside the screen frame
      bool m_attached;
      bool m_followsClick = false;
      bool m_pinned = false;
      const BarSlot* m_opener = nullptr;
      std::string_view m_mainEdge; // "top" or "bottom" when the position names one
      std::string_view m_sideEdge; // "left" or "right" when the position names one
      Align m_alignX = Align::Center;
      Align m_alignY = Align::Center;
    };
  } // namespace

  std::string sourceBar(
      std::span<const BarSlot> bars, const std::unordered_map<std::string, WidgetConfig>& widgets,
      std::string_view panelId, std::string_view anchorBar, std::string_view openingBar
  ) {
    const std::string_view wanted = !anchorBar.empty() ? anchorBar : openingBar;
    const auto find = [&](auto matches) {
      return std::ranges::find_if(bars, [&](const BarSlot& bar) { return bar.joinable && matches(*bar.config); });
    };
    auto it = find([&](const BarConfig& bar) { return bar.name == wanted; });
    if (it == bars.end()) {
      const auto type = panelId == "workspace-layout" ? "workspace_layout" : panelId;
      it = find([&](const BarConfig& bar) { return showsWidget(bar, widgets, type); });
    }
    if (it == bars.end()) {
      it = find([](const BarConfig&) { return true; });
    }
    return it != bars.end() ? it->config->name : std::string();
  }

  Placement resolve(const Request& request, std::span<const BarSlot> bars) { return Resolver(request, bars).run(); }

} // namespace panel_placement
