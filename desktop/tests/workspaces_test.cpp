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
} // namespace

int main() {
  labels();
  labelVisibility();
  changes();
  exitingEntries();
  return 0;
}
