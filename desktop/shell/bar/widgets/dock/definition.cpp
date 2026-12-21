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
  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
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
          field<&Options::combineByApp>({.key = kCombineByApp}),
          field<&Options::showInstanceCount>({.key = kShowInstanceCount}),
          field<&Options::showWindowTitle>({.key = kShowWindowTitle}),
          field<&Options::showAllOutputs>({.key = kShowAllOutputs}),
          field<&Options::onlyActiveWorkspace>({.key = kOnlyActiveWorkspace}),
          field<&Options::hiddenWorkspaces>({.key = kHiddenWorkspaces}),
          field<&Options::groupByWorkspace>({.key = kGroupByWorkspace}),
          field<&Options::hideEmptyWorkspaces>({.key = kHideEmptyWorkspaces}),
          field<&Options::workspaceGroupContent>(
              {.key = kWorkspaceGroupContent, .choices = choices(kWorkspaceGroupContents)}
          ),
          field<&Options::workspaceLabel>({.key = kWorkspaceLabel, .choices = choices(kWorkspaceLabels)}),
          field<&Options::appearance>({.key = kAppearance, .choices = choices(kAppearances)}),
          field<&Options::magnificationScale>(
              {.key = kMagnificationScale, .minValue = 1., .maxValue = 2., .step = .05}
          ),
          field<&Options::iconShadow>({.key = kIconShadow}),
          field<&Options::preferSymbolicIcons>({.key = kPreferSymbolicIcons}),
          field<&Options::colorizeIcons>({.key = kColorizeIcons}),
      },
  };
  return definition;
}
