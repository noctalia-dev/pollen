#include "features/cursors/themes.h"
#include "test_check.h"

#include <X11/Xcursor/Xcursor.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <initializer_list>
#include <memory>
#include <set>

namespace {
  namespace fs = std::filesystem;
  void sample(const fs::path& path, std::initializer_list<unsigned> sizes = {32}) {
    fs::create_directories(path.parent_path());
    std::unique_ptr<XcursorImages, decltype(&XcursorImagesDestroy)> images(
        XcursorImagesCreate(static_cast<int>(sizes.size())), XcursorImagesDestroy
    );
    TEST_CHECK(images);
    for (const auto size : sizes) {
      auto* image = XcursorImageCreate(2, 1);
      TEST_CHECK(image);
      images->images[images->nimage++] = image;
      image->size = size;
      image->xhot = image->yhot = 0;
      image->delay = 0;
      image->pixels[0] = 0xff102030;
      image->pixels[1] = 0x80804000;
    }
    TEST_CHECK(XcursorFilenameSaveImages(path.c_str(), images.get()));
  }
} // namespace

int main() {
  using namespace pollen::cursors;
  auto* temp = g_dir_make_tmp("pollen-cursors-XXXXXX", nullptr);
  TEST_CHECK(temp);
  const fs::path root(temp);
  g_free(temp);
  const auto user = root / "user";
  const auto system = root / "system";
  TEST_CHECK(g_setenv("XCURSOR_PATH", (user.string() + ":" + system.string()).c_str(), true));
  TEST_CHECK(g_setenv("XCURSOR_THEME", "my-theme", true));
  sample(user / "my-theme/cursors/left_ptr", {32, 24, 24, 28});
  std::ofstream(user / "my-theme/index.theme") << "[Icon Theme]\nName=First choice\n";
  sample(system / "my-theme/cursors/text");
  sample(system / "NoIndex/cursors/hand2");
  sample(system / "Hidden/cursors/default");
  std::ofstream(system / "Hidden/index.theme") << "[Icon Theme]\nHidden=true\n";
  fs::create_directories(system / "Icons");
  std::ofstream(system / "Icons/index.theme") << "[Icon Theme]\nName=Only icons\n";
  fs::create_directories(system / "Empty/cursors");
  std::ofstream(user / "my-theme/cursors/wait") << "invalid";

  g_autoptr(GVariant) frames = loginFrames("my-theme", 24);
  TEST_CHECK(g_variant_n_children(frames) == 3);
  unsigned width, height, x, y;
  g_autoptr(GVariant) pixels = nullptr;
  g_variant_get_child(frames, 0, "(uuuu@ay)", &width, &height, &x, &y, &pixels);
  TEST_CHECK(width == 2 && height == 1 && x == 0 && y == 0);
  TEST_CHECK(g_variant_get_size(pixels) == 8);
  const std::uint32_t words[] = {0xff102030, 0x80804000};
  TEST_CHECK(std::memcmp(g_variant_get_data(pixels), words, sizeof(words)) == 0);
  g_autoptr(GVariant) invalid = loginFrames("../my-theme", 24);
  TEST_CHECK(g_variant_n_children(invalid) == 0);
  const auto themes = installed("");
  const std::set<int> stops{24, 28, 32};
  TEST_CHECK(sizes("") == stops);
  TEST_CHECK(sizes("my-theme") == stops);
  TEST_CHECK(sizes("Missing").empty() && sizes("NoIndex").empty());
  TEST_CHECK(themes.choices.size() == 2);
  TEST_CHECK(themes.choices.at("First choice") == "my-theme");
  TEST_CHECK(themes.choices.at("NoIndex") == "NoIndex");
  TEST_CHECK(themes.current == "my-theme");
  const auto& images = themes.samples;
  TEST_CHECK(images.size() == 1 && images.front().width == 2 && images.front().height == 1);
  const std::vector<std::uint8_t> expected{16, 32, 48, 255, 255, 128, 0, 128};
  TEST_CHECK(images.front().rgba == expected);
  TEST_CHECK(installed("my-theme").samples.size() == 1);
  TEST_CHECK(installed("NoIndex").samples.size() == 1);
  const auto missing = installed("Missing");
  TEST_CHECK(missing.current == "Missing" && missing.samples.empty());
  // Two generated color variants and a stable symlink have one display name.
  for (const auto* variant : {"a-variant", "z-variant"}) {
    sample(user / variant / "cursors/left_ptr");
    std::ofstream(user / variant / "index.theme") << "[Icon Theme]\nName=First choice\n";
  }
  sample(user / "z-variant/cursors/text");
  fs::create_directory_symlink("a-variant", user / "First choice");
  const auto inherited = installed("");
  TEST_CHECK(inherited.choices.size() == 2 && inherited.choices.at("First choice") == "my-theme");
  const auto selected = installed("z-variant");
  TEST_CHECK(selected.choices.size() == 2 && selected.choices.at("First choice") == "z-variant");
  TEST_CHECK(selected.current == "z-variant" && selected.samples.size() == 2);
  TEST_CHECK(installed("a-variant").samples.size() == 1);
  TEST_CHECK(g_setenv("XCURSOR_THEME", "z-variant", true));
  TEST_CHECK(installed("my-theme").choices.at("First choice") == "my-theme");
  TEST_CHECK(installed("").choices.at("First choice") == "z-variant");
  TEST_CHECK(installed("").samples.size() == 2);
  TEST_CHECK(sizes("") == std::set<int>{32});
  g_unsetenv("XCURSOR_THEME");
  TEST_CHECK(installed("Unknown").choices.at("First choice") == "First choice");
  fs::create_directories(user / "default");
  std::ofstream(user / "default/index.theme") << "[Icon Theme]\nInherits=my-theme\n";
  TEST_CHECK(sizes("") == stops);
  sample(system / "my-theme/cursors/default", {48});
  TEST_CHECK(sizes("my-theme") == stops);
  std::ofstream(user / "default/index.theme") << "[Icon Theme]\nInherits=default\n";
  TEST_CHECK(sizes("").empty());
  sample(user / "default/cursors/arrow", {40});
  std::ofstream(user / "default/cursors/default") << "invalid";
  TEST_CHECK(sizes("") == std::set<int>{40});
  fs::remove_all(root);
  TEST_CHECK(installed("my-theme").samples.empty());
  const auto empty = installed("");
  TEST_CHECK(empty.choices.empty() && empty.current.empty());
}
