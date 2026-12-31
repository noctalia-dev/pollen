#include "shell/bar/section_layout.h"

#include "core/ui_phase.h"
#include "render/core/render_math.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/interaction.h"
#include "shell/bar/widgets/tray_widget.h"
#include "ui/controls/box.h"
#include "ui/controls/flex.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
  using Widgets = std::vector<std::unique_ptr<Widget>>;
  struct Lane {
    Flex* section;
    Node* slot;
    Widgets& widgets;
    std::vector<BarWidgetRun>& runs;
    float outset = 0.0F;
    float natural = 0.0F;
    float fixed = 0.0F;
  };

  bool participates(const Node* node) { return node && node->visible() && node->participatesInLayout(); }

  Widget* accordionAnchor(const BarWidgetRun& run) {
    Widget* anchor = nullptr;
    for (auto* widget : run.widgets) {
      if (participates(widget->outerNode())) {
        anchor = widget;
        if (run.accordionDirection != BarAccordionDirection::Start) {
          break;
        }
      }
    }
    return anchor;
  }

  // As an accordion unfolds, only the revealed fraction of a non-anchor member contributes to the lane.
  template <class F> void forShrinkable(Lane& lane, bool vertical, F visit) {
    for (const auto& widget : lane.widgets) {
      if (!widget->canShrinkInLane() || !participates(widget->outerNode())) {
        continue;
      }
      const Node* root = widget->root();
      const float extent = vertical ? root->height() : root->width();
      if (extent <= 0.0F) {
        continue;
      }
      float weight = 1.0F;
      if (!widget->barOverflowAllowed()) {
        for (const auto& run : lane.runs) {
          if (run.shell == widget->barShell() && run.accordion && widget.get() != run.accordionAnchor) {
            weight = std::clamp(run.accordionProgress, 0.0F, 1.0F);
            break;
          }
        }
      }
      if (weight > 0.0F) {
        visit(*widget, extent, weight);
      }
    }
  }

  // Share the remaining length between oversize roots. Smaller roots only spend their natural size.
  float mainLimit(Lane& lane, Lane* other, bool vertical, float budget) {
    float limit = 0.0F;
    for (;;) {
      float remaining = budget;
      float count = 0.0F;
      float smallest = std::numeric_limits<float>::max();
      for (auto* part : {&lane, other}) {
        if (!part) {
          continue;
        }
        remaining -= part->fixed;
        forShrinkable(*part, vertical, [&](Widget&, float extent, float weight) {
          if (extent <= limit) {
            remaining -= extent * weight;
          } else {
            count += weight;
            smallest = std::min(smallest, extent);
          }
        });
      }
      if (count == 0.0F) {
        return std::numeric_limits<float>::max();
      }
      limit = std::max(0.0F, remaining / count);
      if (limit <= smallest) {
        return limit;
      }
    }
  }

  HitTestOutset crossAxisOutsetToBody(const Node* node, const Node* body, bool isVertical) {
    if (node == nullptr || body == nullptr) {
      return {};
    }

    float nodeX = 0.0F;
    float nodeY = 0.0F;
    float bodyX = 0.0F;
    float bodyY = 0.0F;
    Node::absolutePosition(node, nodeX, nodeY);
    Node::absolutePosition(body, bodyX, bodyY);

    if (isVertical) {
      return {
          .left = std::max(0.0F, nodeX - bodyX),
          .top = 0.0F,
          .right = std::max(0.0F, (bodyX + body->width()) - (nodeX + node->width())),
          .bottom = 0.0F,
      };
    }

    return {
        .left = 0.0F,
        .top = std::max(0.0F, nodeY - bodyY),
        .right = 0.0F,
        .bottom = std::max(0.0F, (bodyY + body->height()) - (nodeY + node->height())),
    };
  }

  void applyBarWidgetHitTargets(Node* node, const Node* body, bool isVertical) {
    if (node == nullptr || body == nullptr) {
      return;
    }

    if (dynamic_cast<InputArea*>(node) != nullptr || node->clipChildren()) {
      node->setHitTestOutset(crossAxisOutsetToBody(node, body, isVertical));
    }

    for (const auto& child : node->children()) {
      applyBarWidgetHitTargets(child.get(), body, isVertical);
    }
  }

  void placeRunTargets(BarWidgetRun& run, bool vertical) {
    using namespace bar_interaction;
    if (!participates(run.shell)) {
      return;
    }
    // Keep the reveal clip tight for paint, but let the outer members own the shell padding.
    if (run.accordionClip) {
      const float padding = bounds(*run.accordionClip, vertical).start;
      auto outset = run.accordionClip->hitTestOutset();
      (vertical ? outset.top : outset.left) = padding;
      (vertical ? outset.bottom : outset.right) = padding;
      run.accordionClip->setHitTestOutset(outset);
    }
    const float length = bounds(*run.shell, vertical).size();
    const float cross = bounds(*run.shell, !vertical).size();
    const float radius = run.widgets.front()->resolvedBarBackgroundRadius(run.shell->width(), run.shell->height());
    const float origin = run.container ? bounds(*run.container, vertical).start
            + (run.accordionClip ? bounds(*run.accordionClip, vertical).start : 0.F)
                                       : 0.F;
    const float border = run.bg && run.spec.border ? run.spec.borderWidth * run.contentScale : 0.F;
    const Span shell{-origin, length - origin};
    // A partially revealed neighbor reserves its segment even while its input is suppressed.
    partition(
        run.widgets, vertical, shell, [](Widget* w) { return w->outerNode(); },
        [&](Widget* widget, Span slice) {
          auto* node = widget->outerNode();
          auto* box = widget->barHoverBox();
          if (!node->hitTestVisible() || slice.size() <= 0.F) {
            if (box) {
              box->setSize(0, 0);
            }
            return;
          }
          if (widget == run.accordionAnchor) {
            const auto content = bounds(*node, vertical);
            const float revealed = bounds(*run.accordionClip, vertical).size() - std::ceil(content.size());
            slice =
                anchorSegment(slice, content, shell, revealed, run.accordionDirection == BarAccordionDirection::Start);
          }
          extend(*node, vertical, slice);
          if (!box) {
            return;
          }
          highlightSegment(
              *box, vertical, {slice.start + origin, slice.end + origin}, length, cross, radius, border,
              run.contentScale
          );
        }
    );
  }

  void placePlainTargets(
      Lane& lane, bool vertical, float backgroundCross, const Node& underlay, bar_interaction::Span limits
  ) {
    using namespace bar_interaction;
    float x, y, ux, uy;
    Node::absolutePosition(lane.section, x, y);
    Node::absolutePosition(&underlay, ux, uy);
    const float main = vertical ? y : x;
    const float offset = main - (vertical ? uy : ux);
    const float cross = vertical ? x - ux : y - uy;
    const auto slot = bounds(*lane.slot, vertical);
    const float sectionStart = slot.start + bounds(*lane.section, vertical).start;
    Span hit = slot;
    for (const auto& widget : lane.widgets) {
      if (auto* box = widget->barHoverBox(); box && !participates(widget->outerNode())) {
        box->setSize(0, 0);
      }
    }
    partition(
        lane.widgets, vertical, {limits.start - main, limits.end - main},
        [](const auto& w) { return w->layoutBoundsNode(); },
        [&](const auto& widget, Span slice) {
          if (widget->barShell() || widget->isBarClickThrough() || widget->noGapAroundMe()) {
            return;
          }
          auto& node = *widget->outerNode();
          const auto content = bounds(node, vertical);
          const float pad = widget->barBackgroundSpec().padding * widget->contentScale();
          const Span target{std::max(slice.start, content.start - pad), std::min(slice.end, content.end + pad)};
          extend(node, vertical, target);
          if (lane.natural <= slot.size()) {
            hit.start = std::min(hit.start, sectionStart + target.start);
            hit.end = std::max(hit.end, sectionStart + target.end);
          }
          if (auto* box = widget->barHoverBox()) {
            const auto band = bounds(node, !vertical);
            const auto paint = target.centeredOn(content);
            highlight(
                *box, vertical, {offset + paint.start, offset + paint.end}, cross + band.start + band.size() * 0.5F,
                backgroundCross, widget->contentScale()
            );
          }
        }
    );
    extend(*lane.slot, vertical, hit);
  }
} // namespace

void layoutBarSections(BarInstance& instance, Renderer& renderer) {
  UiPhaseScope layoutPhase(UiPhase::Layout);
  const auto& cfg = instance.barConfig;
  const bool isVertical = cfg.position == "left" || cfg.position == "right";
  const bool inwardBefore = cfg.position == "right" || cfg.position == "bottom";
  const int width = static_cast<int>(instance.surface->width());
  const int height = static_cast<int>(instance.surface->height());
  const auto available = barBodyRect(cfg, width, height);
  const auto barAreaW = static_cast<float>(isVertical ? cfg.thickness : available.width);
  const auto barAreaH = static_cast<float>(isVertical ? available.height : cfg.thickness);
  const float slotCross = isVertical ? barAreaW : barAreaH;
  const float availableMain = isVertical ? barAreaH : barAreaW;
  const auto granted =
      static_cast<float>(std::max(0, (isVertical ? width : height) - barAutoHideEdgeGutter(cfg) - cfg.bodyThickness()));
  const auto outlineBefore = static_cast<float>(inwardBefore ? cfg.outlineInner : cfg.outlineOuter);
  const float backgroundCross = std::max(1.0F, std::round(slotCross * cfg.widgetBackgroundThickness));
  // Ends flush with the screen edge have no outline.
  const bool outlinedEnds = cfg.fitContent || cfg.marginEnds.px() > 0;
  const auto padding = static_cast<float>(cfg.padding + (outlinedEnds ? cfg.outlineInner : 0));
  const float pixelScale = renderer.renderScale();
  const bool screenEdgeClick = !cfg.fitContent && cfg.marginEnds.px() == 0 && padding > 0.0F;
  const float paddingInsideSection = screenEdgeClick ? padding : 0.0F;
  const float contentMainStart = screenEdgeClick ? 0.0F : padding;
  const float contentMainEnd = std::max(contentMainStart, availableMain - contentMainStart);
  const float contentMainSpan = contentMainEnd - contentMainStart;
  auto mainSize = [isVertical](const Node& node) { return isVertical ? node.height() : node.width(); };

  auto makeLane = [](BarLane& lane) { return Lane{lane.section, lane.slot, lane.widgets, lane.runs}; };
  Lane start = makeLane(instance.lanes[0]);
  Lane center = makeLane(instance.lanes[1]);
  Lane end = makeLane(instance.lanes[2]);
  // The injected debug indicator has no editable slot. Leave End free for its drop hint.
  if (!end.widgets.empty() && !end.widgets.front()->laneIndex()) {
    end.widgets.front()->root()->setVisible(!instance.reorder);
  }
  const auto lanes = {&start, &center, &end};
  start.section->setJustify(FlexJustify::Start);
  center.section->setJustify(FlexJustify::Center);
  end.section->setJustify(FlexJustify::End);
  if (isVertical) {
    start.section->setPadding(paddingInsideSection, 0.0F, 0.0F, 0.0F);
    end.section->setPadding(0.0F, 0.0F, paddingInsideSection, 0.0F);
  } else {
    start.section->setPadding(0.0F, 0.0F, 0.0F, paddingInsideSection);
    end.section->setPadding(0.0F, paddingInsideSection, 0.0F, 0.0F);
  }

  auto finalizeRuns = [&](std::vector<BarWidgetRun>& runs) {
    for (auto& run : runs) {
      Node* shell = run.shell;
      Box* bg = run.bg;
      Node* content = run.content;
      if (shell == nullptr || content == nullptr) {
        continue;
      }
      if (run.container != nullptr) {
        run.container->layout(renderer);
      }

      float runOutset = 0.0F;
      bool hasVisibleContent = false;
      bool hasInk = false;
      for (Widget* widget : run.widgets) {
        if (widget == nullptr || widget->root() == nullptr) {
          continue;
        }
        hasVisibleContent = hasVisibleContent || participates(widget->outerNode());
        if (widget->barOverflowAllowed() && participates(widget->outerNode())) {
          runOutset = std::max(runOutset, static_cast<float>(widget->inwardOutset(cfg)));
        }
        hasInk = hasInk || widget->hasBarContent();
      }
      if (run.accordion) {
        run.accordionAnchor = accordionAnchor(run);
      }

      shell->setVisible(hasVisibleContent);
      // A lifting run must pass its ink through the decorative shell.
      shell->setClipChildren(runOutset <= 0.0F);
      const float scale = run.contentScale;
      const float iw = content->width();
      const float ih = content->height();
      auto memberMainPos = [isVertical](const Node* node) { return isVertical ? node->y() : node->x(); };
      auto memberMainExtent = [isVertical](const Node* node) { return isVertical ? node->height() : node->width(); };
      auto clearAccordionSuppression = [&run] {
        for (Widget* widget : run.widgets) {
          if (widget != nullptr) {
            widget->setBarPointerSuppressed(false);
          }
        }
      };
      if (!hasInk) {
        shell->setSize(iw, ih);
        if (run.accordionClip != nullptr) {
          run.accordionClip->setPosition(0.0F, 0.0F);
          run.accordionClip->setSize(iw, ih);
        }
        content->setPosition(0.0F, 0.0F);
        if (bg) {
          bg->setVisible(false);
        }
        // No pill to hover: the group renders full-size, so nothing may stay input-suppressed.
        if (run.accordion) {
          clearAccordionSuppression();
        }
        continue;
      }
      const float padMain = bg ? run.spec.padding * scale : 0.F;
      const float fullMain = isVertical ? ih : iw;
      // Collapsed accordion: the shell only spans its always-visible member; the rest are clipped
      // out and revealed as the hover progress lerps the main extent up to the full content size.
      const bool accordionStartDir = run.accordion && run.accordionDirection == BarAccordionDirection::Start;
      float revealMain = fullMain;
      if (run.accordion) {
        if (run.accordionAnchor != nullptr) {
          const float visMain = memberMainExtent(run.accordionAnchor->outerNode());
          const float progress = std::clamp(run.accordionProgress, 0.0F, 1.0F);
          revealMain = visMain + (fullMain - visMain) * progress;
        }
        // Match Flex's logical-pixel positions so right-anchored siblings keep a stable rounding phase.
        revealMain = std::ceil(revealMain);
      }
      // Undecorated groups use the whole slot, just like plain widgets.
      const float shellMain = revealMain + 2.0F * padMain;
      const float shellCross = bg ? backgroundCross : slotCross;
      const float shellW = isVertical ? shellCross : shellMain;
      const float shellH = isVertical ? shellMain : shellCross;
      // Start-direction accordions pin the content's end edge, so the always-visible last member
      // stays put while the hidden ones unfold off the pill's leading edge.
      const float contentMain = accordionStartDir ? shellMain - padMain - fullMain : padMain;
      const float contentX = isVertical ? (shellW - iw) * 0.5F : contentMain;
      const float contentY = isVertical ? contentMain : (shellH - ih) * 0.5F;
      shell->setSize(shellW, shellH);
      if (bg) {
        bg->setVisible(true);
        bg->setSize(shellW, shellH);
        bg->setRadius(run.widgets.front()->resolvedBarBackgroundRadius(shellW, shellH));
      }
      if (run.accordionClip != nullptr) {
        // Reveal window: [padMain, padMain + revealMain] in shell coordinates, for both directions.
        const float bleed = runOutset > 0.0F ? runOutset + std::max(0.0F, slotCross - shellCross) * 0.5F : 0.0F;
        const float before = inwardBefore ? bleed : 0.0F;
        if (isVertical) {
          run.accordionClip->setPosition(-before, padMain);
          run.accordionClip->setSize(shellCross + bleed, revealMain);
        } else {
          run.accordionClip->setPosition(padMain, -before);
          run.accordionClip->setSize(revealMain, shellCross + bleed);
        }
        content->setPosition(contentX - run.accordionClip->x(), contentY - run.accordionClip->y());
      } else {
        content->setPosition(contentX, contentY);
      }
      if (run.accordion) {
        for (Widget* widget : run.widgets) {
          const Node* node = widget != nullptr ? widget->outerNode() : nullptr;
          if (widget == nullptr || node == nullptr || !node->visible() || !node->participatesInLayout()) {
            if (widget != nullptr) {
              widget->setBarPointerSuppressed(false);
            }
            continue;
          }
          const float memberStart = contentMain + memberMainPos(node);
          const float memberEnd = memberStart + memberMainExtent(node);
          const bool memberFullyVisible = memberStart >= padMain - 0.5F && memberEnd <= padMain + revealMain + 0.5F;
          widget->setBarPointerSuppressed(!memberFullyVisible);
        }
      }
    }
  };

  const float emptyFootprint = instance.reorder ? std::min(slotCross, contentMainSpan / 6.F) : 0.F;
  auto measure = [&](Lane& lane) {
    finalizeRuns(lane.runs);
    lane.section->layout(renderer);
    lane.natural = mainSize(*lane.section);
    if (lane.natural < emptyFootprint
        && std::ranges::none_of(
            lane.section->children(),
            [&](const auto& child) { return participates(child.get()) && mainSize(*child) > 0.F; }
        )) {
      lane.natural = emptyFootprint;
    }
  };
  float packed = 0.0F;
  for (auto* lane : lanes) {
    for (auto& run : lane->runs) {
      if (run.accordion) {
        for (Widget* widget : run.widgets) {
          widget->setBarOverflowAllowed(run.accordionExpanded && run.accordionProgress >= 1.0F);
        }
      }
    }
    for (auto& widget : lane->widgets) {
      if (!widget->root()) {
        continue;
      }
      widget->layout(renderer, barAreaW, barAreaH);
      if (widget->barOverflowAllowed() && participates(widget->outerNode())) {
        lane->outset = std::max(lane->outset, static_cast<float>(widget->inwardOutset(cfg)));
      }
    }
    lane->outset = std::min(lane->outset, granted);
    measure(*lane);
    if (lane->natural > 0.0F) {
      if (packed > 0.0F) {
        packed += static_cast<float>(cfg.widgetSpacing);
      }
      packed += lane->natural;
    }
  }

  auto emptyFittedBar = [&] {
    return cfg.fitContent && mainSize(*start.section) + mainSize(*center.section) + mainSize(*end.section) <= 0.F;
  };
  if (emptyFootprint > 0.F && emptyFittedBar()) {
    packed = 0.F;
  }
  const bool pack = cfg.fitContent && packed <= contentMainSpan;
  instance.body =
      cfg.fitContent ? fittedBarBody(available, isVertical, packed > 0.0F ? packed + 2.0F * padding : 0.0F) : available;
  auto& body = *instance.contentClip;
  body.setPosition(static_cast<float>(instance.body.x), static_cast<float>(instance.body.y));
  body.setSize(static_cast<float>(instance.body.width), static_cast<float>(instance.body.height));
  body.setClipChildren(instance.inwardOutset == 0);
  body.setVisible(instance.body.width > 0 && instance.body.height > 0);
  instance.hoverUnderlay->setVisible(body.visible());
  if (!body.visible()) {
    return;
  }

  auto place = [&](Lane& lane, float pos, float length, float offset = 0.0F) {
    const float before = inwardBefore ? lane.outset : 0.0F;
    const float cross = isVertical ? lane.section->width() : lane.section->height();
    const float at = before + snapToBufferPixel((slotCross - cross) * 0.5F, pixelScale);
    if (isVertical) {
      lane.slot->setPosition(outlineBefore - before, pos);
      lane.slot->setSize(slotCross + lane.outset, length);
      lane.section->setPosition(at, offset);
    } else {
      lane.slot->setPosition(pos, outlineBefore - before);
      lane.slot->setSize(length, slotCross + lane.outset);
      lane.section->setPosition(offset, at);
    }
    // Lifting widgets may also spread past the ends of a lane that fits.
    lane.slot->setClipChildren(lane.outset <= 0.0F || lane.natural > length);
    applyBarWidgetHitTargets(lane.section, &body, isVertical);
    for (auto& run : lane.runs) {
      placeRunTargets(run, isVertical);
    }
  };

  if (pack) {
    // Snap absolute origins rather than adding rounded lane lengths and accumulating their errors.
    const float origin = isVertical ? body.y() : body.x();
    float cursor = origin + (mainSize(body) - packed) * 0.5F;
    for (auto* lane : lanes) {
      const float startPixel = snapToBufferPixel(cursor, pixelScale);
      // Flex can snap the last child up to half a buffer pixel past the natural end. Keep the clip outside it.
      const float endPixel = ceilToBufferPixel(startPixel + lane->natural + 0.5F / pixelScale, pixelScale);
      place(*lane, startPixel - origin, endPixel - startPixel);
      if (lane->natural > 0.0F) {
        cursor += lane->natural + static_cast<float>(cfg.widgetSpacing);
      }
    }
  } else {
    for (auto* lane : lanes) {
      lane->fixed = lane->natural;
      forShrinkable(*lane, isVertical, [&](Widget&, float extent, float weight) { lane->fixed -= extent * weight; });
    }
    auto constrain = [&](Lane& lane, float limit) {
      bool changed = false;
      forShrinkable(lane, isVertical, [&](Widget& widget, float extent, float) {
        if (extent > limit) {
          changed |= widget.constrainInLane(renderer, limit, barAreaW, barAreaH);
        }
      });
      if (changed) {
        measure(lane);
      }
    };
    auto fit = [&](Lane& lane, float length) {
      if (lane.natural > length && lane.natural > lane.fixed) {
        constrain(lane, mainLimit(lane, nullptr, isVertical, length));
      }
    };
    auto laneExpands = [](const Flex* section) {
      return std::ranges::any_of(section->children(), [](const auto& child) { return child->flexGrow() > 0.0F; });
    };

    // Flex only hands out free space once the lane's main size is known, so an expanding lane is laid out again
    // at its slot size. Not when its content overflows the slot: the natural size keeps the overflow clipping
    // from the far end, which is what keeps the end lane's last widgets reachable.
    auto stretchLaneToSlot = [&](Flex* section, float slotMain) {
      const float naturalMain = isVertical ? section->height() : section->width();
      if (!laneExpands(section) || slotMain <= naturalMain) {
        return;
      }
      section->arrange(
          renderer,
          isVertical ? LayoutRect{.width = section->width(), .height = slotMain}
                     : LayoutRect{.width = slotMain, .height = section->height()}
      );
    };

    float startSlotMain;
    float endSlotMain;
    if (center.natural > 0.0F) {
      const float fixedSides = std::max(start.fixed, end.fixed);
      fit(center, std::max(0.0F, contentMainSpan - 2.0F * fixedSides));
      const float length = std::min(contentMainSpan, center.natural);
      const float mid = contentMainStart + contentMainSpan * 0.5F;
      float pos = mid - length * 0.5F;
      float offset = snapToBufferPixel((length - center.natural) * 0.5F, pixelScale);
      for (const auto& widget : center.widgets) {
        const Node* anchor = widget->layoutBoundsNode();
        if (widget->isAnchor() && participates(anchor)) {
          pos = mid - (isVertical ? anchor->y() : anchor->x()) - mainSize(*anchor) * 0.5F;
          offset = 0.0F;
          break;
        }
      }
      float first = contentMainStart;
      float last = std::max(first, contentMainEnd - length);
      if (center.fixed < center.natural && last - first >= start.fixed + end.fixed) {
        first += start.fixed;
        last -= end.fixed;
      }
      pos =
          std::clamp(snapToBufferPixel(pos, pixelScale), first, std::max(first, floorToBufferPixel(last, pixelScale)));
      const float centerEnd = ceilToBufferPixel(pos + length, pixelScale);
      startSlotMain = std::max(0.0F, pos - contentMainStart);
      endSlotMain = std::max(0.0F, contentMainEnd - centerEnd);
      fit(start, startSlotMain);
      fit(end, endSlotMain);
      place(center, pos, length, offset);
    } else {
      // Without a center, preserve both lanes' fixed items before sharing remaining space.
      if (start.natural + end.natural > contentMainSpan) {
        const float limit = mainLimit(start, &end, isVertical, contentMainSpan);
        constrain(start, limit);
        constrain(end, limit);
      }
      endSlotMain = std::min(ceilToBufferPixel(end.natural, pixelScale), contentMainSpan);
      startSlotMain = std::min(start.natural, contentMainSpan - endSlotMain);
      const bool startExpands = laneExpands(start.section);
      const bool endExpands = laneExpands(end.section);
      if (startExpands || endExpands) {
        const float spare = std::max(0.0F, contentMainSpan - startSlotMain - endSlotMain);
        const float share = startExpands && endExpands ? floorToBufferPixel(spare * 0.5F, pixelScale) : spare;
        startSlotMain += startExpands ? share : 0.0F;
        endSlotMain += endExpands ? share : 0.0F;
      }
      place(center, contentMainStart + startSlotMain, 0.0F);
    }
    if (emptyFittedBar()) {
      instance.body = {};
      body.setSize(0.0F, 0.0F);
      body.setVisible(false);
      instance.hoverUnderlay->setVisible(false);
      return;
    }
    stretchLaneToSlot(start.section, startSlotMain);
    stretchLaneToSlot(end.section, endSlotMain);
    place(start, contentMainStart, startSlotMain);
    place(
        end, contentMainEnd - endSlotMain, endSlotMain,
        floorToBufferPixel(endSlotMain - mainSize(*end.section), pixelScale)
    );
  }

  float bx, by;
  Node::absolutePosition(&body, bx, by);
  const float origin = isVertical ? by : bx;
  float boundary = origin;
  Lane* previous = nullptr;
  float previousEnd = 0.F;
  for (auto* lane : lanes) {
    const auto content = bar_interaction::occupied(*lane->slot, *lane->section, isVertical);
    if (content.size() <= 0.F) {
      continue;
    }
    if (previous) {
      const float split = std::max(boundary, origin + (previousEnd + content.start) * 0.5F);
      placePlainTargets(*previous, isVertical, backgroundCross, *instance.hoverUnderlay, {boundary, split});
      boundary = split;
    }
    previous = lane;
    previousEnd = content.end;
  }
  if (previous) {
    placePlainTargets(
        *previous, isVertical, backgroundCross, *instance.hoverUnderlay,
        {boundary, std::max(boundary, origin + mainSize(body))}
    );
  }
  // The tray shares its final outer hit margins with its first and last items.
  for (auto* lane : lanes) {
    for (const auto& widget : lane->widgets) {
      if (auto* tray = dynamic_cast<TrayWidget*>(widget.get())) {
        tray->layoutBarItems(backgroundCross);
      }
    }
  }
  if (screenEdgeClick) {
    auto extendHitTestOutsetToScreenEdge = [&](Node* node, bool atStart) {
      if (node == nullptr) {
        return;
      }
      auto hitTestOutset = node->hitTestOutset();
      if (atStart) {
        if (isVertical) {
          hitTestOutset.top += paddingInsideSection;
        } else {
          hitTestOutset.left += paddingInsideSection;
        }
      } else {
        if (isVertical) {
          hitTestOutset.bottom += paddingInsideSection;
        } else {
          hitTestOutset.right += paddingInsideSection;
        }
      }
      node->setHitTestOutset(hitTestOutset);
    };
    if (!start.widgets.empty()) {
      auto* widget = start.widgets.front().get();
      extendHitTestOutsetToScreenEdge(widget->outerNode(), true);
      extendHitTestOutsetToScreenEdge(widget->root(), true);
    }
    if (!end.widgets.empty()) {
      auto* widget = end.widgets.back().get();
      extendHitTestOutsetToScreenEdge(widget->outerNode(), false);
      extendHitTestOutsetToScreenEdge(widget->root(), false);
    }
  }
}
