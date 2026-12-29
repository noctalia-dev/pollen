#include "shell/bar/widgets/dock/definition.h"

namespace {
  template <typename T, std::size_t N> auto choices(const pollen::desktop::ipc::EnumOption<T> (&options)[N]) {
    std::vector<pollen::desktop::bar::WidgetSettingChoice<T>> result;
    result.reserve(N);
    for (const auto& option : options) {
      result.push_back({option.value, std::string(option.key), std::string(option.labelKey)});
    }
    return result;
  }
} // namespace

const pollen::desktop::bar::WidgetDefinition<DockWidgetOptions>& dockWidgetDefinition() {
  using namespace pollen::desktop::ipc::dock;
  using pollen::desktop::bar::field;
  using Options = DockWidgetOptions;
  using Presentation = settings::WidgetSettingPresentation;
  using Visibility = settings::WidgetSettingVisibility;
  static const auto definition = [] {
    Visibility combine{{kGroupByWorkspace, {"false"}}, {kWorkspaceGroupContent, {"icons"}}};
    combine.all.push_back({kShowRunning, {"true"}});
    const Visibility titles{{kShowRunning, {"false"}}, {kGroupByWorkspace, {"false"}}};
    Visibility grouped;
    grouped.all = {{kShowRunning, {"true"}}, {kGroupByWorkspace, {"true"}}};
    auto labeled = grouped;
    labeled.all.push_back({kWorkspaceLabel, {"name", "number", "id"}});
    auto hideEmpty = grouped;
    hideEmpty.all.push_back({kOnlyActiveWorkspace, {"false"}});
    const Visibility magnified{kAppearance, {"auto", "magnified"}};
    return pollen::desktop::bar::WidgetDefinition<Options>{
        .type = "dock",
        .fields = {
            field<&Options::pinned>(
                {.key = kPinned,
                 .presentation =
                     settings::WidgetSettingPresentation{
                         .labelKey = "settings.widgets.settings.pinned.dock-label",
                         .descriptionKey = "settings.widgets.settings.pinned.dock-description"
                     }}
            ),
            field<&Options::showRunning>({.key = kShowRunning}),
            field<&Options::combineByApp>({.key = kCombineByApp, .presentation = Presentation{.visibleWhen = combine}}),
            field<&Options::showInstanceCount>(
                {.key = kShowInstanceCount, .presentation = Presentation{.group = "dock.apps"}}
            ),
            field<&Options::showWindowTitle>(
                {.key = kShowWindowTitle,
                 .presentation = Presentation{.group = "dock.apps", .visibleWhen = titles, .horizontalBarOnly = true}}
            ),
            field<&Options::liveWindowPreviews>(
                {.key = kLiveWindowPreviews, .presentation = Presentation{.group = "dock.apps"}}
            ),
            field<&Options::previewSize>(
                {.key = kPreviewSize,
                 .choices = choices(kPreviewSizes),
                 .presentation =
                     Presentation{.group = "dock.apps", .visibleWhen = Visibility{kLiveWindowPreviews, {"true"}}}}
            ),
            field<&Options::showAllOutputs>(
                {.key = kShowAllOutputs, .presentation = Presentation{.group = "dock.scope"}}
            ),
            field<&Options::onlyActiveWorkspace>(
                {.key = kOnlyActiveWorkspace, .presentation = Presentation{.group = "dock.scope"}}
            ),
            field<&Options::hiddenWorkspaces>(
                {.key = kHiddenWorkspaces,
                 .presentation =
                     Presentation{.group = "dock.scope", .visibleWhen = Visibility{kOnlyActiveWorkspace, {"false"}}}}
            ),
            field<&Options::groupByWorkspace>(
                {.key = kGroupByWorkspace,
                 .presentation =
                     Presentation{.group = "dock.workspaces", .visibleWhen = Visibility{kShowRunning, {"true"}}}}
            ),
            field<&Options::hideEmptyWorkspaces>(
                {.key = kHideEmptyWorkspaces,
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = hideEmpty}}
            ),
            field<&Options::workspaceGroupContent>(
                {.key = kWorkspaceGroupContent,
                 .choices = choices(kWorkspaceGroupContents),
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = grouped}}
            ),
            field<&Options::workspaceGroupCapsule>(
                {.key = kWorkspaceGroupCapsule,
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = grouped}}
            ),
            field<&Options::workspaceLabel>(
                {.key = kWorkspaceLabel,
                 .choices = choices(kWorkspaceLabels),
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = grouped}}
            ),
            field<&Options::workspaceLabelBadge>(
                {.key = kWorkspaceLabelBadge,
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = labeled}}
            ),
            field<&Options::workspaceLabelPlacement>(
                {.key = kWorkspaceLabelPlacement,
                 .choices = choices(kWorkspaceLabelPlacements),
                 .presentation = Presentation{.group = "dock.workspaces", .visibleWhen = labeled}}
            ),
            field<&Options::appearance>({.key = kAppearance, .choices = choices(kAppearances)}),
            field<&Options::magnificationScale>(
                {.key = kMagnificationScale,
                 .minValue = 1.,
                 .maxValue = 2.,
                 .step = .05,
                 .presentation = Presentation{.group = "appearance", .visibleWhen = magnified}}
            ),
            field<&Options::iconShadow>(
                {.key = kIconShadow, .presentation = Presentation{.group = "appearance", .visibleWhen = magnified}}
            ),
            field<&Options::preferSymbolicIcons>(
                {.key = kPreferSymbolicIcons, .presentation = Presentation{.group = "appearance"}}
            ),
            field<&Options::colorizeIcons>({.key = kColorizeIcons}),
        },
    };
  }();
  return definition;
}
