#include "shell/bar/section_layout.h"

#include "core/ui_phase.h"
#include "render/core/render_math.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/bar_surface_geometry.h"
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
    std::vector<BarCapsuleRun>& runs;
    float outset = 0.0F;
    float natural = 0.0F;
    float fixed = 0.0F;
  };

  bool participates(const Node* node) { return node && node->visible() && node->participatesInLayout(); }

  const Node* accordionAnchor(const BarCapsuleRun& run) {
    // Fall back to the first visible member at the fixed edge if the configured one disappeared.
    const Node* anchor = nullptr;
    for (const auto* widget : run.widgets) {
      if (participates(widget->outerNode())) {
        anchor = widget->outerNode();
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
          if (run.shell == widget->barCapsuleShell() && run.accordion && widget->outerNode() != accordionAnchor(run)) {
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

  // Cross-axis inset of per-member pills inside capsule groups.
  constexpr float kGroupHoverCrossInset = 2.0F;

  // Sizes a run's hover overlays after the capsule geometry is final. Single runs (and plain
  // widgets) get one overlay covering the whole shell; group runs get one pill per member so
  // only the hovered member lights up.
  void placeCapsuleHoverBoxes(
      BarCapsuleRun& run, bool isVertical, float shellW, float shellH, float contentX, float contentY,
      float capsuleRadius, float widgetHoverPadding
  ) {
    if (run.hoverBoxes.empty()) {
      return;
    }
    if (run.container == nullptr) {
      Box* box = run.hoverBoxes.front();
      if (box == nullptr) {
        return;
      }
      box->setPosition(0.0F, 0.0F);
      box->setSize(shellW, shellH);
      box->setRadius(capsuleRadius);
      return;
    }
    const float scale = run.contentScale;
    const float crossInset = kGroupHoverCrossInset * scale;
    // Use the normal per-widget inset, independent of the shared capsule's configurable
    // padding, so grouped and standalone widgets receive the same hover treatment.
    const float mainInset = widgetHoverPadding * scale;
    const float shellMain = isVertical ? shellH : shellW;
    const float shellCross = isVertical ? shellW : shellH;
    const float contentMain = isVertical ? contentY : contentX;
    const float crossExtent = std::max(0.0F, shellCross - 2.0F * crossInset);
    for (std::size_t i = 0; i < run.widgets.size() && i < run.hoverBoxes.size(); ++i) {
      // outerNode(), not root(): the outer gesture area is what the run container lays out, so it
      // carries the member's position; root() sits at (0,0) inside it.
      Node* member = run.widgets[i] != nullptr ? run.widgets[i]->outerNode() : nullptr;
      Box* box = run.hoverBoxes[i];
      if (member == nullptr || box == nullptr) {
        continue;
      }
      // Skip hidden members: Flex leaves them at stale (0,0) geometry.
      if (!member->visible() || !member->participatesInLayout()) {
        box->setSize(0.0F, 0.0F);
        continue;
      }
      const float rootStart = contentMain + (isVertical ? member->y() : member->x());
      const float rootExtent = isVertical ? member->height() : member->width();
      const float mainStart = std::max(0.0F, rootStart - mainInset);
      const float mainExtent = std::max(0.0F, std::min(shellMain, rootStart + rootExtent + mainInset) - mainStart);
      if (isVertical) {
        box->setPosition(crossInset, mainStart);
        box->setSize(crossExtent, mainExtent);
      } else {
        box->setPosition(mainStart, crossInset);
        box->setSize(mainExtent, crossExtent);
      }
      const float pillRadius = std::max(0.0F, std::min(box->width(), box->height()) * 0.5F);
      box->setRadius(std::min(pillRadius, std::max(0.0F, capsuleRadius - crossInset)));
    }
  }

  struct CapsuleMemberGeometry {
    std::size_t widgetIndex = 0;
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float sliceStart = 0.0F;
    float sliceEnd = 0.0F;

    float mainStart(bool isVertical) const noexcept { return isVertical ? y : x; }
    float mainEnd(bool isVertical) const noexcept { return mainStart(isVertical) + (isVertical ? height : width); }
  };

  std::vector<CapsuleMemberGeometry>
  capsuleMemberSlices(const BarCapsuleRun& run, bool isVertical, float widgetHoverPadding) {
    std::vector<CapsuleMemberGeometry> members;
    if (run.shell == nullptr) {
      return members;
    }
    members.reserve(run.widgets.size());

    float shellX = 0.0F;
    float shellY = 0.0F;
    Node::absolutePosition(run.shell, shellX, shellY);
    for (std::size_t i = 0; i < run.widgets.size(); ++i) {
      Widget* widget = run.widgets[i];
      Node* root = widget != nullptr ? widget->outerNode() : nullptr;
      if (root == nullptr || !root->visible() || !root->participatesInLayout() || !root->hitTestVisible()) {
        continue;
      }

      float rootX = 0.0F;
      float rootY = 0.0F;
      Node::absolutePosition(root, rootX, rootY);
      members.push_back(
          CapsuleMemberGeometry{
              .widgetIndex = i,
              .x = rootX - shellX,
              .y = rootY - shellY,
              .width = root->width(),
              .height = root->height(),
          }
      );
    }

    const float shellMain = isVertical ? run.shell->height() : run.shell->width();
    for (std::size_t i = 0; i < members.size(); ++i) {
      auto& member = members[i];
      const float memberStart = member.mainStart(isVertical);
      const float memberEnd = member.mainEnd(isVertical);
      const float pad = widgetHoverPadding * run.widgets[member.widgetIndex]->contentScale();
      float before = pad;
      float after = pad;

      if (i > 0) {
        before = std::min(before, std::max(0.0F, (memberStart - members[i - 1].mainEnd(isVertical)) * 0.5F));
      }
      if (i + 1 < members.size()) {
        after = std::min(after, std::max(0.0F, (members[i + 1].mainStart(isVertical) - memberEnd) * 0.5F));
      }

      if (members.size() > 1) {
        if (i == 0) {
          before = after;
        }
        if (i + 1 == members.size()) {
          after = before;
        }
      }
      if (run.hasPaintedCapsuleBackground) {
        if (i == 0) {
          before = std::min(before, std::max(0.0F, memberStart));
        }
        if (i + 1 == members.size()) {
          after = std::min(after, std::max(0.0F, shellMain - memberEnd));
        }
      }
      member.sliceStart = memberStart - before;
      member.sliceEnd = memberEnd + after;
    }
    return members;
  }

  // Extends each member's hit target across the capsule padding and half the gap to its
  // neighbors, so hover/click coverage matches the capsule ink instead of stopping at the
  // content edge. Runs after applyBarWidgetHitTargets (which replaces outsets each layout).
  void extendCapsuleHitTargets(std::vector<BarCapsuleRun>& runs, bool isVertical, float widgetHoverPadding) {
    for (auto& run : runs) {
      if (run.shell == nullptr || run.hoverBoxes.empty()) {
        continue;
      }

      // Single runs (capsule or ghost pill): the hover overlay rect is the hit region.
      if (run.container == nullptr) {
        Widget* widget = !run.widgets.empty() ? run.widgets.front() : nullptr;
        Box* box = run.hoverBoxes.front();
        auto* area = widget != nullptr ? widget->outerNode() : nullptr;
        if (area == nullptr || box == nullptr || !area->visible() || !area->participatesInLayout()) {
          continue;
        }
        const float areaStart = isVertical ? area->y() : area->x();
        const float areaEnd = areaStart + (isVertical ? area->height() : area->width());
        const float boxStart = isVertical ? box->y() : box->x();
        const float boxEnd = boxStart + (isVertical ? box->height() : box->width());
        auto outset = area->hitTestOutset();
        if (isVertical) {
          outset.top += std::max(0.0F, areaStart - boxStart);
          outset.bottom += std::max(0.0F, boxEnd - areaEnd);
        } else {
          outset.left += std::max(0.0F, areaStart - boxStart);
          outset.right += std::max(0.0F, boxEnd - areaEnd);
        }
        area->setHitTestOutset(outset);
        continue;
      }

      // Tile only laid-out members; hidden ones keep stale geometry, and members clipped out of a
      // collapsed accordion are input-suppressed so their slice belongs to the visible member.
      const auto laidOut = capsuleMemberSlices(run, isVertical, widgetHoverPadding);
      const float shellMain = isVertical ? run.shell->height() : run.shell->width();
      float minSliceStart = 0.0F;
      float maxSliceEnd = shellMain;
      for (const auto& member : laidOut) {
        const std::size_t i = member.widgetIndex;
        Node* area = run.widgets[i]->outerNode();
        const float memberStart = member.mainStart(isVertical);
        const float memberEnd = member.mainEnd(isVertical);
        const float sliceStart = member.sliceStart;
        const float sliceEnd = member.sliceEnd;
        minSliceStart = std::min(minSliceStart, sliceStart);
        maxSliceEnd = std::max(maxSliceEnd, sliceEnd);

        auto outset = area->hitTestOutset();
        const float before = std::max(0.0F, memberStart - sliceStart);
        const float after = std::max(0.0F, sliceEnd - memberEnd);
        if (isVertical) {
          outset.top += before;
          outset.bottom += after;
        } else {
          outset.left += before;
          outset.right += after;
        }
        area->setHitTestOutset(outset);
      }
      auto shellOutset = run.shell->hitTestOutset();
      if (isVertical) {
        shellOutset.top += std::max(0.0F, -minSliceStart);
        shellOutset.bottom += std::max(0.0F, maxSliceEnd - shellMain);
      } else {
        shellOutset.left += std::max(0.0F, -minSliceStart);
        shellOutset.right += std::max(0.0F, maxSliceEnd - shellMain);
      }
      run.shell->setHitTestOutset(shellOutset);
    }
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
  const float capsuleCross = std::max(1.0F, std::round(slotCross * cfg.capsuleThickness));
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

  Lane start{instance.startSection, instance.startSlot, instance.startWidgets, instance.startCapsuleRuns};
  Lane center{instance.centerSection, instance.centerSlot, instance.centerWidgets, instance.centerCapsuleRuns};
  Lane end{instance.endSection, instance.endSlot, instance.endWidgets, instance.endCapsuleRuns};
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

  auto finalizeCapsules = [&, widgetHoverPadding = cfg.widgetCapsulePadding](std::vector<BarCapsuleRun>& runs) {
    for (auto& run : runs) {
      Node* shell = run.shell;
      Box* bg = run.bg;
      Node* content = run.content;
      if (shell == nullptr || bg == nullptr || content == nullptr) {
        continue;
      }
      if (run.container != nullptr) {
        run.container->layout(renderer);
      }

      float runOutset = 0.0F;
      bool hasVisibleContent = false;
      bool hasCapsuleContent = false;
      for (Widget* widget : run.widgets) {
        if (widget == nullptr || widget->root() == nullptr) {
          continue;
        }
        hasVisibleContent = hasVisibleContent || participates(widget->outerNode());
        if (widget->barOverflowAllowed() && participates(widget->outerNode())) {
          runOutset = std::max(runOutset, static_cast<float>(widget->inwardOutset(cfg)));
        }
        hasCapsuleContent = hasCapsuleContent || widget->shouldShowBarCapsule();
      }
      const bool hasPaintedFill = resolveColorSpec(scaleAlpha(run.spec.fill, run.spec.opacity)).a > 0.0F;
      const bool hasPaintedBorder =
          run.spec.border.has_value() && run.spec.borderWidth > 0.0F && resolveColorSpec(*run.spec.border).a > 0.0F;
      run.hasPaintedCapsuleBackground = hasCapsuleContent && (hasPaintedFill || hasPaintedBorder);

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
      if (!hasCapsuleContent) {
        shell->setSize(iw, ih);
        if (run.accordionClip != nullptr) {
          run.accordionClip->setPosition(0.0F, 0.0F);
          run.accordionClip->setSize(iw, ih);
        }
        content->setPosition(0.0F, 0.0F);
        bg->setVisible(false);
        bg->setPosition(0.0F, 0.0F);
        bg->setSize(iw, ih);
        placeCapsuleHoverBoxes(run, isVertical, iw, ih, 0.0F, 0.0F, std::min(iw, ih) * 0.5F, widgetHoverPadding);
        // No pill to hover: the group renders full-size, so nothing may stay input-suppressed.
        if (run.accordion) {
          clearAccordionSuppression();
        }
        continue;
      }
      const float pad = run.spec.padding * scale;
      const float padMain = pad;
      const float fullMain = isVertical ? ih : iw;
      // Collapsed accordion: the shell only spans its always-visible member; the rest are clipped
      // out and revealed as the hover progress lerps the main extent up to the full content size.
      const bool accordionStartDir = run.accordion && run.accordionDirection == BarAccordionDirection::Start;
      float revealMain = fullMain;
      if (run.accordion) {
        const Node* visibleMember = accordionAnchor(run);
        if (visibleMember != nullptr) {
          const float visMain = memberMainExtent(visibleMember);
          const float progress = std::clamp(run.accordionProgress, 0.0F, 1.0F);
          revealMain = visMain + (fullMain - visMain) * progress;
        }
        // Match Flex's logical-pixel positions so right-anchored siblings keep a stable rounding phase.
        revealMain = std::ceil(revealMain);
      }
      // Cross-size is the fixed capsuleCross, independent of per-widget content scale: scaling a widget
      // enlarges its glyph/text inside the fixed-height pill rather than resizing the capsule (so a
      // differently scaled member can't grow or split its capsule group). The main axis is content plus
      // per-widget padding, so an icon-only widget reads as a near-circular pill at the default padding
      // and widens as padding increases.
      const float shellMain = revealMain + 2.0F * padMain;
      const float shellCross = capsuleCross;
      const float shellW = isVertical ? shellCross : shellMain;
      const float shellH = isVertical ? shellMain : shellCross;
      // Start-direction accordions pin the content's end edge, so the always-visible last member
      // stays put while the hidden ones unfold off the pill's leading edge.
      const float contentMain = accordionStartDir ? shellMain - padMain - fullMain : padMain;
      const float contentX = isVertical ? (shellW - iw) * 0.5F : contentMain;
      const float contentY = isVertical ? contentMain : (shellH - ih) * 0.5F;
      shell->setSize(shellW, shellH);
      bg->setVisible(true);
      bg->setPosition(0.0F, 0.0F);
      bg->setSize(shellW, shellH);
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
      const Widget* radiusSource = !run.widgets.empty() ? run.widgets.front() : nullptr;
      const float capsuleRadius = radiusSource != nullptr ? radiusSource->resolvedBarCapsuleRadius(shellW, shellH)
                                                          : std::max(0.0F, std::min(shellW, shellH) * 0.5F);
      bg->setRadius(capsuleRadius);
      if (run.container == nullptr) {
        placeCapsuleHoverBoxes(run, isVertical, shellW, shellH, contentX, contentY, capsuleRadius, widgetHoverPadding);
      }
      // Members outside the reveal window are clipped out; while collapsed (or collapsing) the
      // non-primary members are pointer-suppressed by reveal window so their hidden slots don't
      // capture clicks. While expanded, every valid layout member stays unsuppressed so hover
      // tracking and member interactions remain active across the reveal animation.
      if (run.accordion) {
        for (Widget* widget : run.widgets) {
          const Node* node = widget != nullptr ? widget->outerNode() : nullptr;
          if (widget == nullptr || node == nullptr || !node->visible() || !node->participatesInLayout()) {
            if (widget != nullptr) {
              widget->setBarPointerSuppressed(false);
            }
            continue;
          }
          if (run.accordionExpanded) {
            widget->setBarPointerSuppressed(false);
          } else {
            const float memberStart = contentMain + memberMainPos(node);
            const float memberEnd = memberStart + memberMainExtent(node);
            const bool memberFullyVisible = memberStart >= padMain - 0.5F && memberEnd <= padMain + revealMain + 0.5F;
            widget->setBarPointerSuppressed(!memberFullyVisible);
          }
        }
      }
    }
  };

  auto measure = [&](Lane& lane) {
    finalizeCapsules(lane.runs);
    lane.section->layout(renderer);
    lane.natural = mainSize(*lane.section);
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
      if (auto* tray = dynamic_cast<TrayWidget*>(widget.get())) {
        tray->setCapsuleCross(capsuleCross);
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
    extendCapsuleHitTargets(lane.runs, isVertical, cfg.widgetCapsulePadding);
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
    if (cfg.fitContent && start.natural + center.natural + end.natural <= 0.0F) {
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

  // Ghost pills for capsule-less widgets: positioned on the bar-level underlay with the
  // metrics an enabled capsule would have (capsuleCross across the bar, capsule padding
  // along it). Runs after sections are positioned so absolute coordinates are final; the
  // widget's hit target is widened to match the pill.
  if (instance.hoverUnderlay != nullptr) {
    float underlayX = 0.0F;
    float underlayY = 0.0F;
    Node::absolutePosition(instance.hoverUnderlay, underlayX, underlayY);
    auto placeGhostPills = [&](std::vector<std::unique_ptr<Widget>>& widgets) {
      for (auto& widget : widgets) {
        Box* box = widget->barHoverBox();
        Node* root = widget->outerNode();
        if (box == nullptr || root == nullptr || widget->barCapsuleShell() != nullptr) {
          continue;
        }
        if (!root->visible() || !root->participatesInLayout()) {
          box->setSize(0.0F, 0.0F);
          continue;
        }
        float rootX = 0.0F;
        float rootY = 0.0F;
        Node::absolutePosition(root, rootX, rootY);
        rootX -= underlayX;
        rootY -= underlayY;
        const float mainExtent = isVertical ? root->height() : root->width();
        const float pad = mainExtent > 0.5F ? widget->barCapsuleSpec().padding * widget->contentScale() : 0.0F;
        const float hoverW = isVertical ? capsuleCross : root->width() + 2.0F * pad;
        const float hoverH = isVertical ? root->height() + 2.0F * pad : capsuleCross;
        box->setPosition(
            isVertical ? rootX + (root->width() - capsuleCross) * 0.5F : rootX - pad,
            isVertical ? rootY - pad : rootY + (root->height() - capsuleCross) * 0.5F
        );
        box->setSize(hoverW, hoverH);
        box->setRadius(widget->resolvedBarCapsuleRadius(hoverW, hoverH));
        if (auto* area = dynamic_cast<InputArea*>(root)) {
          auto outset = area->hitTestOutset();
          if (isVertical) {
            outset.top += pad;
            outset.bottom += pad;
          } else {
            outset.left += pad;
            outset.right += pad;
          }
          area->setHitTestOutset(outset);
        }
      }
    };
    placeGhostPills(instance.startWidgets);
    placeGhostPills(instance.centerWidgets);
    placeGhostPills(instance.endWidgets);

    auto placeGroupHoverPills = [&](std::vector<BarCapsuleRun>& runs) {
      for (auto& run : runs) {
        if (run.container == nullptr || run.shell == nullptr) {
          continue;
        }
        float shellX = 0.0F;
        float shellY = 0.0F;
        Node::absolutePosition(run.shell, shellX, shellY);
        shellX -= underlayX;
        shellY -= underlayY;
        const float shellMainStart = isVertical ? shellY : shellX;
        const Widget* radiusSource = !run.widgets.empty() ? run.widgets.front() : nullptr;
        for (Widget* widget : run.widgets) {
          Node* root = widget != nullptr ? widget->outerNode() : nullptr;
          Box* box = widget != nullptr ? widget->barHoverBox() : nullptr;
          if (box != nullptr
              && (root == nullptr || !root->visible() || !root->participatesInLayout() || !root->hitTestVisible())) {
            box->setSize(0.0F, 0.0F);
          }
        }

        const auto laidOut = capsuleMemberSlices(run, isVertical, instance.barConfig.widgetCapsulePadding);
        for (const auto& member : laidOut) {
          Widget* widget = run.widgets[member.widgetIndex];
          Box* box = widget->barHoverBox();
          if (box == nullptr) {
            continue;
          }

          const float rootX = shellX + member.x;
          const float rootY = shellY + member.y;
          const float mainStart = shellMainStart + member.sliceStart;
          const float mainEnd = shellMainStart + member.sliceEnd;
          const float mainExtent = std::max(0.0F, mainEnd - mainStart);
          const float hoverW = isVertical ? capsuleCross : mainExtent;
          const float hoverH = isVertical ? mainExtent : capsuleCross;
          box->setPosition(
              isVertical ? rootX + (member.width - capsuleCross) * 0.5F : mainStart,
              isVertical ? mainStart : rootY + (member.height - capsuleCross) * 0.5F
          );
          box->setSize(hoverW, hoverH);
          box->setRadius(
              radiusSource != nullptr ? radiusSource->resolvedBarCapsuleRadius(hoverW, hoverH)
                                      : widget->resolvedBarCapsuleRadius(hoverW, hoverH)
          );
        }
      }
    };
    placeGroupHoverPills(instance.startCapsuleRuns);
    placeGroupHoverPills(instance.centerCapsuleRuns);
    placeGroupHoverPills(instance.endCapsuleRuns);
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
    if (!instance.startWidgets.empty()) {
      auto* widget = instance.startWidgets.front().get();
      extendHitTestOutsetToScreenEdge(widget->outerNode(), true);
      extendHitTestOutsetToScreenEdge(widget->root(), true);
    }
    if (!instance.endWidgets.empty()) {
      auto* widget = instance.endWidgets.back().get();
      extendHitTestOutsetToScreenEdge(widget->outerNode(), false);
      extendHitTestOutsetToScreenEdge(widget->root(), false);
    }
  }
}
