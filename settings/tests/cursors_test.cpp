#include "features/cursors/themes.h"
#include "test_check.h"

#include <X11/Xcursor/Xcursor.h>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <memory>

namespace {
  namespace fs = std::filesystem;
  void sample(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::unique_ptr<XcursorImages, decltype(&XcursorImagesDestroy)> images(
        XcursorImagesCreate(1), XcursorImagesDestroy
    );
    TEST_CHECK(images);
    auto* image = XcursorImageCreate(2, 1);
    TEST_CHECK(image);
    images->images[0] = image;
    images->nimage = 1;
    image->size = 32;
    image->xhot = image->yhot = 0;
    image->delay = 0;
    image->pixels[0] = 0xff102030;
    image->pixels[1] = 0x80804000;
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
  sample(user / "my-theme/cursors/left_ptr");
  std::ofstream(user / "my-theme/index.theme") << "[Icon Theme]\nName=First choice\n";
  sample(system / "my-theme/cursors/text");
  sample(system / "NoIndex/cursors/hand2");
  sample(system / "Hidden/cursors/default");
  std::ofstream(system / "Hidden/index.theme") << "[Icon Theme]\nHidden=true\n";
  fs::create_directories(system / "Icons");
  std::ofstream(system / "Icons/index.theme") << "[Icon Theme]\nName=Only icons\n";
  fs::create_directories(system / "Empty/cursors");
  std::ofstream(user / "my-theme/cursors/wait") << "invalid";

  const auto themes = installed();
  TEST_CHECK(themes.size() == 2);
  TEST_CHECK(themes[0].id == "my-theme" && themes[0].label == "First choice");
  TEST_CHECK(themes[1].id == "NoIndex" && themes[1].label == "NoIndex");
  const auto images = samples(themes, "my-theme");
  TEST_CHECK(images.size() == 1 && images.front().width == 2 && images.front().height == 1);
  const std::vector<std::uint8_t> expected{16, 32, 48, 255, 255, 128, 0, 128};
  TEST_CHECK(images.front().rgba == expected);
  TEST_CHECK(samples(themes, "").size() == 1);
  TEST_CHECK(samples(themes, "NoIndex").size() == 1);
  TEST_CHECK(samples(themes, "Missing").empty());
  fs::remove_all(root);
  TEST_CHECK(samples(themes, "my-theme").empty());
  TEST_CHECK(installed().empty());
}
