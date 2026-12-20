#include "tests/test_check.h"
#include "util/packed_string_map.h"

int main() {
  PackedStringMap<int> empty;
  empty.finish();
  TEST_CHECK(empty.find("a") == nullptr);

  PackedStringMap<int> map;
  map.add("b.title", 2);
  map.add("a", 1);
  map.add("b", 3);
  map.add("a", 4); // A later duplicate replaces the earlier value.
  map.finish();
  TEST_CHECK(map.size() == 3);
  TEST_CHECK(map.find("a") != nullptr && *map.find("a") == 4);
  TEST_CHECK(map.find("b") != nullptr && *map.find("b") == 3);
  TEST_CHECK(map.find("b.title") != nullptr && *map.find("b.title") == 2);
  // Prefixes, extensions and empty keys of stored keys are not matches.
  TEST_CHECK(map.find("b.") == nullptr);
  TEST_CHECK(map.find("b.titles") == nullptr);
  TEST_CHECK(map.find("") == nullptr);
  TEST_CHECK(map.find("z") == nullptr);

  map.clear();
  map.finish();
  TEST_CHECK(map.find("a") == nullptr);
  return 0;
}
