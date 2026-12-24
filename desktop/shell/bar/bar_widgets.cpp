#include "shell/bar/bar_widgets.h"

#include "config/config_service.h"
#include "core/log.h"
#include "render/scene/input_area.h"
#include "shell/bar/bar_context.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/widget_factory.h"
#include "shell/bar/widgets/plugin_widget.h"
#include "shell/panel/panel_manager.h"
#include "shell/tooltip/tooltip_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
  constexpr Logger kLog("bar");

  struct WidgetShell {
    std::unique_ptr<Node> node;
    Box* bg = nullptr;
  };

  WidgetShell makeWidgetShell(const WidgetBackgroundSpec& spec, float scale) {
    WidgetShell shell{.node = ui::node({})};
    shell.node->setClipChildren(true);
    if (!spec.enabled) {
      return shell;
    }
    shell.node->addChild(
        ui::box({
            .out = &shell.bg,
            .fill = scaleAlpha(spec.fill, spec.opacity),
            .configure = [&spec, scale](Box& bg) {
              if (spec.border.has_value()) {
                bg.setBorder(*spec.border, spec.borderWidth * scale);
              } else {
                bg.clearBorder();
              }
              bg.setZIndex(-1);
            },
        })
    );
    return shell;
  }
} // namespace

void createBarWidgets(BarInstance& instance, const BarContext& context) {
  instance.deadZone.resolve(instance.barConfig);

  const auto& widgetConfigs = context.config.config().widgets;
  // A shared background replaces member backgrounds only while the group is mounted.
  auto createWidget = [&](const std::string& name, const WidgetBackgroundSpec* groupSpec,
                          const std::optional<ColorSpec>* groupForeground, std::vector<std::unique_ptr<Widget>>& dest) {
    const WidgetConfig* wcPtr = nullptr;
    if (auto it = widgetConfigs.find(name); it != widgetConfigs.end()) {
      wcPtr = &it->second;
    }
    const std::string_view widgetType =
        wcPtr != nullptr && !wcPtr->type.empty() ? std::string_view(wcPtr->type) : std::string_view(name);
    const CommonWidgetOptions options =
        resolveCommonWidgetOptions(instance.barConfig, wcPtr, widgetType, instance.barConfig.scale);
    if (!options.enabled) {
      return;
    }
    auto widget = context.widgetFactory.create(
        name, instance.output, options.contentScale, instance.barConfig.position, instance.barConfig.name,
        static_cast<float>(instance.barConfig.widgetSpacing), options.enableScroll
    );
    if (widget == nullptr) {
      return;
    }
    widget->setConfigName(name);
    widget->applyCommonOptions(options, std::format("widget.{}", name));
    widget->setActionContext(
        IpcInvocationContext{
            .widgetName = name,
            .widgetType = std::string(widgetType),
            .barName = instance.barConfig.name,
            .output = instance.output,
        }
    );
    widget->resolveGestureBindings(
        widgetType, wcPtr, &instance.barConfig.actions, std::format("bar.{}", instance.barConfig.name), &context.actions
    );
    widget->setBarBackgroundSpec(groupSpec != nullptr ? *groupSpec : options.background);
    widget->setBarBackgroundThickness(instance.barConfig.widgetBackgroundThickness);
    instance.inwardOutset = std::max(instance.inwardOutset, widget->inwardOutset(instance.barConfig));
    if (options.color.has_value()) {
      widget->setWidgetForeground(options.color);
    } else if (groupForeground != nullptr && groupForeground->has_value()) {
      widget->setWidgetForeground(*groupForeground);
    } else if (instance.barConfig.widgetColor.has_value()) {
      widget->setWidgetForeground(instance.barConfig.widgetColor);
    }
    if (options.iconColor.has_value()) {
      widget->setWidgetIconColor(options.iconColor);
    } else if (groupForeground != nullptr && groupForeground->has_value()) {
      widget->setWidgetIconColor(*groupForeground);
    } else if (instance.barConfig.widgetIconColor.has_value()) {
      widget->setWidgetIconColor(instance.barConfig.widgetIconColor);
    }
    dest.push_back(std::move(widget));
  };

  // Expand group tokens into contiguous member widgets.
  auto createWidgets = [&](const std::vector<std::string>& names, std::vector<std::unique_ptr<Widget>>& dest) {
    for (const auto& name : names) {
      if (isGroupToken(name)) {
        const BarGroup* group = findBarGroup(instance.barConfig, groupTokenId(name));
        if (group == nullptr) {
          kLog.warn("bar.{}: lane entry \"{}\" has no matching group", instance.barConfig.name, name);
          continue;
        }
        if (!group->enabled) {
          continue;
        }
        const WidgetBackgroundSpec groupSpec = backgroundSpecFromGroup(instance.barConfig, *group);
        for (const auto& member : group->members) {
          createWidget(member, &groupSpec, groupSpec.enabled ? &group->foreground : nullptr, dest);
        }
        continue;
      }
      createWidget(name, nullptr, nullptr, dest);
    }
  };

  instance.inwardOutset = 0;
  auto& [start, center, end] = instance.lanes;
  createWidgets(instance.barConfig.startWidgets, start.widgets);
  createWidgets(instance.barConfig.centerWidgets, center.widgets);
  createWidgets(instance.barConfig.endWidgets, end.widgets);

#ifndef NDEBUG
  // A fitted host must be able to disappear when its last configured widget is empty.
  if (instance.barConfig.fitContent) {
    return;
  }
  // Prepend a red "debug" pill to the end section if running a debug build
  auto debugWidget = context.widgetFactory.create(
      "debug_indicator", instance.output, instance.barConfig.scale, instance.barConfig.position,
      instance.barConfig.name, static_cast<float>(instance.barConfig.widgetSpacing)
  );
  if (debugWidget != nullptr) {
    debugWidget->setConfigName("debug_indicator");
    debugWidget->applyCommonOptions(
        resolveCommonWidgetOptions(instance.barConfig, nullptr, "debug_indicator", instance.barConfig.scale),
        "widget.debug_indicator"
    );
    debugWidget->create();
    end.widgets.insert(end.widgets.begin(), std::move(debugWidget));
  }
#endif
}

void mountBarWidgets(BarInstance& instance, const BarContext& context) {
  const bool isVertical = instance.barConfig.position == "left" || instance.barConfig.position == "right";
  const auto widgetSpacing = static_cast<float>(instance.barConfig.widgetSpacing);
  const bool hoverHighlight = instance.barConfig.hoverHighlight;

  instance.hover.reset();
  if (instance.hoverUnderlay != nullptr) {
    while (!instance.hoverUnderlay->children().empty()) {
      instance.hoverUnderlay->removeChild(instance.hoverUnderlay->children().back().get());
    }
  }

  // Hover overlay: sits above the background (same zIndex, later sibling) and below the
  // content; fill/visibility are driven by the hover animation.
  auto addHoverBox = [hoverHighlight](Widget& widget, Node& shell) {
    if (!hoverHighlight || !widget.wantsBarHoverHighlight()) {
      return;
    }
    Box* boxPtr = nullptr;
    shell.addChild(
        ui::box({
            .out = &boxPtr,
            .visible = false,
            .configure = [](Box& box) { box.setZIndex(-1); },
        })
    );
    widget.setBarHoverBox(boxPtr);
  };

  auto attach = [&](std::vector<std::unique_ptr<Widget>>& widgets, std::vector<BarWidgetRun>& runs, Flex* section) {
    if (section == nullptr) {
      return;
    }

    for (auto& widget : widgets) {
      widget->setAnimationManager(&instance.animations);
      widget->setAttachedPopupCallback([&context, surface = instance.surface.get()](bool open) {
        context.attachedPopupChanged(surface->wlSurface(), open);
      });
      widget->setUpdateCallback([surface = instance.surface.get()] { surface->requestUpdate(); });
      widget->setRedrawCallback([surface = instance.surface.get()] { surface->requestRedraw(); });
      widget->setFrameTickRequestCallback([surface = instance.surface.get()] { surface->requestFrameTick(); });
      if (auto* plugin = dynamic_cast<PluginWidget*>(widget.get()); plugin != nullptr) {
        plugin->setUpdateDeferralCallback([] {
          auto* panel = PanelManager::current();
          return panel != nullptr && panel->isPanelTransitionActive();
        });
      }
      widget->setPanelToggleCallback([inst = &instance](
                                         std::string_view panelId, std::string_view panelContext,
                                         std::optional<float> anchorSurfaceX, std::optional<float> anchorSurfaceY,
                                         Widget::PanelActivation activation
                                     ) {
        const auto [anchorX, anchorY] =
            inst->toOutputLocal(anchorSurfaceX.value_or(inst->pointer.x), anchorSurfaceY.value_or(inst->pointer.y));
        PanelOpenRequest request{
            .output = inst->output,
            .anchorX = anchorX,
            .anchorY = anchorY,
            .hasAnchorPosition = true,
            .context = panelContext,
            .sourceBarName = inst->barConfig.name
        };
        if (activation == Widget::PanelActivation::Open) {
          PanelManager::instance().openPanel(std::string(panelId), request);
        } else {
          PanelManager::instance().togglePanel(std::string(panelId), request);
        }
        // Bar tooltips stay suppressed while any panel opened from the bar is alive.
        if (PanelManager::instance().isOpenPanel(panelId)) {
          TooltipManager::instance().suppressBarTooltipsForPanel(panelId);
        }
      });

      widget->create();
      instance.hover.addWidget(*widget);
    }

    runs.clear();

    auto addPlainWidget = [&](Widget& widget) {
      widget.setBarShell(nullptr);
      // No shell: the hover pill lives on the bar-level underlay (unclipped, no layout
      // footprint) and is positioned after sections are laid out.
      if (hoverHighlight
          && instance.hoverUnderlay != nullptr
          && !widget.isBarClickThrough()
          && !widget.noGapAroundMe()) {
        addHoverBox(widget, *instance.hoverUnderlay);
      }
      auto* added = section->addChild(widget.releaseRoot());
      if (widget.noGapAroundMe()) {
        section->setChildGapExcluded(added, true);
      }
      if (widget.expandsInLane()) {
        added->setFlexGrow(1.0F);
      }
    };

    auto addSingleWidget = [&](Widget& widget) {
      const auto& spec = widget.barBackgroundSpec();
      auto [shell, bgPtr] = makeWidgetShell(spec, widget.contentScale());
      Node* shellPtr = shell.get();
      addHoverBox(widget, *shellPtr);
      shellPtr->addChild(widget.releaseRoot());
      widget.setBarShell(shellPtr);
      if (auto* area = dynamic_cast<InputArea*>(widget.root())) {
        area->setTooltipAnchorNode(shellPtr);
      }
      runs.push_back(
          BarWidgetRun{
              .shell = shellPtr,
              .bg = bgPtr,
              .container = nullptr,
              .content = widget.outerNode(),
              .spec = spec,
              .contentScale = widget.contentScale(),
              .widgets = {&widget},
          }
      );
      auto* added = section->addChild(std::move(shell));
      if (widget.noGapAroundMe()) {
        section->setChildGapExcluded(added, true);
      }
      // The shell, not the widget root, is the lane's flex child.
      if (widget.expandsInLane()) {
        added->setFlexGrow(1.0F);
      }
    };

    // A group's shell owns spacing, hover and accordion clipping even without a background.

    std::size_t index = 0;
    while (index < widgets.size()) {
      auto& widget = widgets[index];
      if (widget->root() == nullptr) {
        ++index;
        continue;
      }

      const auto& spec = widget->barBackgroundSpec();
      if (widget->isAnchor() || spec.group.empty()) {
        if (spec.enabled) {
          addSingleWidget(*widget);
        } else {
          addPlainWidget(*widget);
        }
        ++index;
        continue;
      }

      std::size_t runEnd = index + 1;
      while (runEnd < widgets.size()
             && widgets[runEnd] != nullptr
             && widgets[runEnd]->root() != nullptr
             && !widgets[runEnd]->isAnchor()
             && widgets[runEnd]->barBackgroundSpec().group == spec.group) {
        ++runEnd;
      }

      if (runEnd - index < 2) {
        addSingleWidget(*widget);
        ++index;
        continue;
      }

      auto [shell, bgPtr] = makeWidgetShell(spec, widget->contentScale());
      Node* shellPtr = shell.get();

      // Visual order: with accordion + Start direction the always-visible first member sits last,
      // so the hidden members unfold before it along the lane's main axis. Flex children,
      // and run.widgets must follow this same order.
      const bool accordion = spec.accordion;
      const bool accordionStart = accordion && spec.accordionDirection == BarAccordionDirection::Start;
      std::vector<std::size_t> memberOrder;
      memberOrder.reserve(runEnd - index);
      if (accordionStart) {
        for (std::size_t memberIndex = index + 1; memberIndex < runEnd; ++memberIndex) {
          memberOrder.push_back(memberIndex);
        }
        memberOrder.push_back(index);
      } else {
        for (std::size_t memberIndex = index; memberIndex < runEnd; ++memberIndex) {
          memberOrder.push_back(memberIndex);
        }
      }

      for (const auto memberIndex : memberOrder) {
        addHoverBox(*widgets[memberIndex], *shellPtr);
      }

      auto inner = ui::flex(
          isVertical ? FlexDirection::Vertical : FlexDirection::Horizontal,
          {
              .align = FlexAlign::Center,
              .gap = spec.widgetSpacing.value_or(widgetSpacing),
          }
      );
      Flex* innerPtr = inner.get();
      innerPtr->setMirrorInRtl(false);
      // Accordion members are clipped to the reveal window, not the padded shell: the background
      // padding is wider than the member gap at larger padding values, which would otherwise leave
      // the next member's leading edge showing inside the collapsed pill.
      Node* clipPtr = nullptr;
      if (accordion) {
        auto clip = ui::node({});
        clipPtr = clip.get();
        clipPtr->setClipChildren(true);
        clipPtr->addChild(std::move(inner));
        shellPtr->addChild(std::move(clip));
      } else {
        shellPtr->addChild(std::move(inner));
      }

      BarWidgetRun run;
      run.shell = shellPtr;
      run.bg = bgPtr;
      run.container = innerPtr;
      run.content = innerPtr;
      run.spec = spec;
      run.contentScale = widget->contentScale();
      run.accordion = accordion;
      run.accordionDurationMs = spec.accordionDurationMs.value_or(static_cast<float>(kBarRevealDurationMs));
      run.accordionDelayMs = spec.accordionDelayMs.value_or(static_cast<float>(kBarRevealDelayMs));
      run.accordionClip = clipPtr;
      run.accordionDirection = spec.accordionDirection;

      for (const std::size_t memberIndex : memberOrder) {
        auto& member = widgets[memberIndex];
        member->setBarShell(shellPtr);
        run.widgets.push_back(member.get());
        auto* added = innerPtr->addChild(member->releaseRoot());
        if (auto* area = dynamic_cast<InputArea*>(member->root())) {
          area->setTooltipAnchorNode(shellPtr);
        }
        if (member->noGapAroundMe()) {
          innerPtr->setChildGapExcluded(added, true);
        }
      }

      runs.push_back(std::move(run));
      section->addChild(std::move(shell));
      index = runEnd;
    }
  };

  for (auto& lane : instance.lanes) {
    attach(lane.widgets, lane.runs, lane.section);
  }
}
