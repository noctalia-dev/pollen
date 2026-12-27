#include "appearance.h"
#include "pollen-desktop-ipc/client.h"
#include "test_check.h"

#include <ctime>
#include <utility>

int main() {
  namespace ipc = pollen::desktop::ipc;
  std::tm local{.tm_min = 13, .tm_hour = 15, .tm_mday = 6, .tm_mon = 4, .tm_year = 125, .tm_isdst = -1};
  const auto time = std::mktime(&local);
  const auto missing = greeter::Appearance::query({});
  TEST_CHECK(!missing.colors && !missing.randomMask && missing.cornerRadiusScale == 1.0F);
  TEST_CHECK(missing.clock(time).time == "15:13");
  TEST_CHECK(missing.clock(time).date == "Tuesday, 05/06/25");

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
  TEST_CHECK(appearance.clock(time).time == "03:13 PM");
  TEST_CHECK(appearance.clock(time).date == "2025-05-06");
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
