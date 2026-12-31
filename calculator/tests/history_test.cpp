#include "history/history.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <fstream>

int main() {
  namespace fs = std::filesystem;
  char dir[] = "/tmp/pollen-calc-XXXXXX";
  TEST_CHECK(mkdtemp(dir) != nullptr);
  const auto root = fs::path(dir) / "state";
  const auto file = root / "history.json";
  calc::History history(root);
  TEST_CHECK(!history.remember() && !history.failed());
  for (int i = 0; i < 101; ++i) {
    auto number = std::to_string(i);
    history.add({number, {number, false, number}});
  }
  TEST_CHECK(!fs::exists(root));
  TEST_CHECK(history.entries().size() == 100);
  TEST_CHECK(history.entries().back().expression == "1");
  history.setRemember(true);
  TEST_CHECK(history.remember() && !history.failed());
  TEST_CHECK(fs::status(file).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
  calc::History other(root);
  TEST_CHECK(other.remember() && other.entries().size() == 100);
  TEST_CHECK(other.entries().front().expression == "100");
  other.clear();
  history.add({"1 ÷ 3", {"0.333333", true, "1 / 3"}});
  calc::History loaded(root);
  TEST_CHECK(loaded.entries().size() == 1);
  TEST_CHECK(loaded.entries().front().answer.approximate);
  TEST_CHECK(loaded.entries().front().answer.recall == "1 / 3");
  loaded.add({"sin(π÷2)", {"1", false, "1"}, calc::Angle::Radians});
  calc::History angles(root);
  TEST_CHECK(!angles.failed() && angles.entries().size() == 2);
  TEST_CHECK(std::get<calc::Angle>(angles.entries().front().context) == calc::Angle::Radians);
  TEST_CHECK(std::holds_alternative<std::monostate>(angles.entries().back().context));
  constexpr calc::programmer::Format hex{16, 8, false};
  loaded.add({"FA | 5", {"FF", false, "255"}, hex});
  calc::History words(root);
  TEST_CHECK(!words.failed() && words.entries().size() == 3);
  TEST_CHECK(std::get<calc::programmer::Format>(words.entries().front().context) == hex);
  TEST_CHECK(words.entries().front().answer.recall == "255");
  TEST_CHECK(std::holds_alternative<std::monostate>(words.entries().back().context));
  loaded.setRemember(false);
  TEST_CHECK(loaded.entries().size() == 3 && !loaded.remember());
  history.add({"1 + 1", {"2", false, "2"}});
  TEST_CHECK(!fs::exists(file));
  TEST_CHECK(calc::History(root).entries().empty());

  std::ofstream(file) << R"([{"expression":"A","result":"A","recall":"10","approximate":false,
                              "angle":"deg","word":{"base":16,"bits":8,"signed":false}}])";
  calc::History conflicting(root);
  TEST_CHECK(conflicting.failed() && conflicting.entries().empty());

  std::ofstream(file) << "[{}]";
  calc::History damaged(root);
  TEST_CHECK(damaged.failed() && damaged.entries().empty());
  damaged.setRemember(false);
  TEST_CHECK(!fs::exists(file));
  fs::create_directory(file);
  calc::History blocked(root);
  blocked.setRemember(false);
  TEST_CHECK(blocked.failed() && fs::is_directory(file));
  calc::History missing("");
  missing.setRemember(true);
  TEST_CHECK(!missing.remember() && missing.failed());
  fs::remove_all(dir);
}
