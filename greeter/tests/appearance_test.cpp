#include "appearance.h"
#include "pollen-desktop-ipc/client.h"
#include "test_check.h"

#include <utility>

int main() {
  namespace ipc = pollen::desktop::ipc;
  const auto missing = greeter::Appearance::query({});
  TEST_CHECK(!missing.colors && !missing.randomMask);

  ipc::LockAppearance settings;
  settings.defaultPath = "color:#123456";
  settings.wallpapers = {
      {"left", "color:#bbccdd00"},
      {"right", ""},
      {"broken", "color:invalid"},
      {"unreadable", "/dev/null/not-an-image.png"},
      {"relative", "wallpaper.png"},
      {"nonfile", "/dev/zero"},
      {"remote", "https://example.invalid/bg.png"},
      {"local", "/proc/self/exe"}
  };
  settings.panel = {0.55F, false};
  settings.cornerRadiusScale = 0.5F;
  settings.passwordStyle = ipc::appearance::randomStyle;
  settings.timeFormat = "%I:%M %p";
  settings.dateFormat = "%Y-%m-%d";
  const auto appearance = greeter::Appearance::fromDesktop(std::move(settings));
  TEST_CHECK(appearance.timeFormat == "%I:%M %p");
  TEST_CHECK(appearance.dateFormat == "%Y-%m-%d");
  TEST_CHECK(appearance.panel.opacity == 0.55F && !appearance.panel.blur);
  TEST_CHECK(appearance.randomMask && appearance.cornerRadiusScale == 0.5F);
  TEST_CHECK(appearance.wallpaper("left").color == hex("#bbccdd"));
  TEST_CHECK(appearance.wallpaper("new").color == hex("#123456"));
  TEST_CHECK(appearance.wallpaper("local").image == "/proc/self/exe");
  for (const auto* name : {"right", "broken", "unreadable", "relative", "nonfile", "remote"}) {
    const auto& wallpaper = appearance.wallpaper(name);
    TEST_CHECK(!wallpaper.color && wallpaper.image.empty());
  }
}
