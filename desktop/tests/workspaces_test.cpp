#include "shell/bar/widgets/workspaces/geometry.h"
#include "shell/bar/widgets/workspaces/model.h"
#include "test_check.h"

#include <vector>

namespace {
  using namespace shell::workspaces;

  int outputs[2];
  auto* const left = reinterpret_cast<wl_output*>(&outputs[0]);
  auto* const right = reinterpret_cast<wl_output*>(&outputs[1]);

  State state(std::string id, bool active = false, wl_output* output = left) {
    return {.workspace = {.id = std::move(id), .active = active}, .output = output};
  }

  void labels() {
    WorkspacesWidgetOptions options;
    TEST_CHECK(label({.id = "10", .name = "web"}, 0, options) == "10");
    TEST_CHECK(label({.id = "x", .name = "3: mail"}, 0, options) == "3");
    TEST_CHECK(label({.id = "x", .name = "éclair"}, 0, options) == "é");
    TEST_CHECK(label({.id = "x"}, 4, options) == "5");
    options.labelSource = WorkspacesLabelSource::Name;
    options.maxLabelChars = 3;
    TEST_CHECK(label({.id = "10", .name = "browser"}, 0, options) == "bro");
    TEST_CHECK(label({.id = "1000"}, 0, options) == "1000");

    TEST_CHECK(tooltip({.id = "1", .name = "web"}, "web", true).empty());
    TEST_CHECK(tooltip({.id = "1", .name = "web"}, "web", false) == "web");
    TEST_CHECK(tooltip({.id = "1"}, "1", true).empty());
  }

  void labelVisibility() {
    const Workspace empty{.id = "1"};
    const Workspace active{.id = "1", .active = true};
    const Workspace occupied{.id = "1", .occupied = true};
    WorkspacesWidgetOptions options;
    TEST_CHECK(showsLabel(empty, "1", false, options) && !showsLabel(empty, "", false, options));
    options.labelsOnlyWhenOccupied = true;
    TEST_CHECK(!showsLabel(empty, "1", false, options));
    TEST_CHECK(showsLabel(active, "1", false, options) && showsLabel(occupied, "1", false, options));
    options.style = WorkspacesStyle::FocusHint;
    TEST_CHECK(!showsLabel(occupied, "1", true, options));
    TEST_CHECK(showsLabel(active, "", true, options) && !showsLabel(active, "", false, options));
    options.showLabels = false;
    TEST_CHECK(!showsLabel(active, "1", true, options));
  }

  void changes() {
    WorkspacesWidgetOptions options;
    const std::vector before{state("1", true), state("2")};
    TEST_CHECK(compare(before, before, options) == Change::None);
    const std::vector switched{state("1"), state("2", true)};
    TEST_CHECK(compare(before, switched, options) == Change::State);
    options.hideWhenEmpty = true;
    TEST_CHECK(compare(before, switched, options) == Change::Visibility);
    TEST_CHECK(compare(before, std::vector{state("1", true), state("3")}, options) == Change::Structure);
    TEST_CHECK(compare(before, std::vector{state("1", true), state("2", false, right)}, options) == Change::Structure);
    TEST_CHECK(compare(before, std::vector{state("1", true)}, options) == Change::Structure);
  }

  // Closed workspaces keep their place in the row while they shrink away.
  void exitingEntries() {
    const WorkspacesWidgetOptions options;
    std::vector<Snapshot> snapshots;
    for (const auto* id : {"1", "2", "3", "4"}) {
      snapshots.push_back({.key = identityKey(state(id)), .workspace = {.id = id}, .output = left, .label = id});
    }
    const std::vector current{state("1"), state("3", true), state("5"), state("3", false, right)};
    const auto entries = mergeEntries(current, snapshots, false, options);
    std::string order;
    for (const auto& entry : entries) {
      order += entry.workspace.id + (entry.exiting ? "-" : entry.snapshot != nullptr ? "=" : "+");
    }
    TEST_CHECK(order == "1=2-3=5+3+4-");
    TEST_CHECK(entries[2].snapshot == &snapshots[2] && entries[4].output == right);
    TEST_CHECK(mergeEntries(current, {}, false, options).size() == current.size());
  }

  // Gaps open and close with the pills they separate.
  void flow() {
    Flow flow;
    flow.setGap(4.0F);
    flow.add({10}, {1});
    flow.add({20}, {1});
    flow.add({}, {});
    const std::optional<float> targets[]{std::nullopt, 20.0F, 30.0F};
    flow.retarget([&](std::size_t index) { return targets[index]; });
    flow.place();
    TEST_CHECK(flow.moving() && flow[1].x == 14.0F && flow.extent() == 34.0F && flow.targetExtent() == 54.0F);
    TEST_CHECK(!flow.advance(SpringStep(kLayoutSpring, 0.05)));
    const float visibility = flow[0].opacity;
    TEST_CHECK(visibility > 0 && visibility < 1);
    TEST_CHECK(flow[1].gapProgress == visibility && flow[2].gapProgress == flow[2].opacity);
    TEST_NEAR(flow[1].x, flow[0].width + 4 * visibility, 1e-5F);
    TEST_NEAR(flow[2].x, flow[1].x + 20 + 4 * flow[2].opacity, 1e-5F);

    const std::optional<float> reversed[]{10.0F, 20.0F, std::nullopt};
    flow.retarget([&](std::size_t index) { return reversed[index]; });
    TEST_CHECK(!flow.advance(SpringStep(kLayoutSpring, 0.001)));
    TEST_CHECK(flow[0].opacity < visibility);
    TEST_CHECK(flow.advance(SpringStep(kLayoutSpring, 1)));
    TEST_CHECK(!flow.moving() && flow[2].width == 0 && flow[2].opacity == 0 && flow[2].gapProgress == 0);
    TEST_CHECK(flow[0].x == 0 && flow[1].x == 14 && flow.extent() == 34);
    flow.erase(2);
    flow.place();
    TEST_CHECK(flow.extent() == 34);
  }
} // namespace

int main() {
  labels();
  labelVisibility();
  changes();
  exitingEntries();
  flow();
  return 0;
}
