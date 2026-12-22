#include "dbus/tray/tray_dbusmenu.h"
#include "dbus/tray/tray_item_properties.h"
#include "dbus/tray/tray_path_resolver.h"
#include "test_check.h"

#include <algorithm>

namespace {

  void testPathOnlyCandidatesPreferHintMatches() {
    const auto hints = tray::pathNameHints("/org/ayatana/NotificationItem/steam_client");
    TEST_CHECK(std::ranges::contains(hints, "steam"));

    const std::vector<std::string> names = {":1.4", "org.freedesktop.DBus", "com.valvesoftware.Steam", ":1.9"};
    const auto candidates = tray::pathOnlyCandidates(names, hints);
    // Hint matches first, then unique names; unrelated well-known names are skipped.
    TEST_CHECK((candidates == std::vector<std::string>{"com.valvesoftware.Steam", ":1.4", ":1.9"}));

    std::vector<std::string> many;
    many.reserve(40);
    for (int i = 0; i < 40; ++i) {
      many.push_back(":1." + std::to_string(i));
    }
    TEST_CHECK(tray::pathOnlyCandidates(many, {}).size() == 16);
  }

  void testMenuEntryPropertiesAndRemoval() {
    TrayMenuEntry entry;
    tray::applyMenuEntryProperties(
        entry,
        {{"label", sdbus::Variant{std::string{"_Open__File"}}},
         {"toggle-type", sdbus::Variant{std::string{"checkmark"}}},
         {"toggle-state", sdbus::Variant{std::int32_t{1}}},
         {"enabled", sdbus::Variant{false}}}
    );
    TEST_CHECK(entry.label == "Open_File");
    TEST_CHECK(entry.checkmark && !entry.radio && entry.toggleState == 1);
    TEST_CHECK(!entry.enabled);

    // ItemsPropertiesUpdated removals reset to defaults; untouched properties stay.
    tray::applyMenuEntryProperties(entry, {}, false, {"enabled", "toggle-state"});
    TEST_CHECK(entry.enabled && entry.toggleState == -1);
    TEST_CHECK(entry.label == "Open_File");

    entry.id = 3;
    TEST_CHECK(tray::displayableMenuEntry(entry));
    entry.visible = false;
    TEST_CHECK(!tray::displayableMenuEntry(entry));
  }

  void testBestPixmapIsLargestValid() {
    const std::vector<tray::IconPixmapTuple> pixmaps = {
        {16, 16, std::vector<std::uint8_t>(16 * 16 * 4)},
        {64, 64, std::vector<std::uint8_t>(10)}, // truncated data: skipped
        {32, 32, std::vector<std::uint8_t>(32 * 32 * 4)},
    };
    std::vector<std::uint8_t> argb;
    std::int32_t w = 0;
    std::int32_t h = 0;
    TEST_CHECK(tray::pickBestPixmap(pixmaps, argb, w, h));
    TEST_CHECK(w == 32 && h == 32 && argb.size() == 32 * 32 * 4);
    TEST_CHECK(!tray::pickBestPixmap({}, argb, w, h));
    TEST_CHECK(argb.empty() && w == 0);
  }

} // namespace

int main() {
  testPathOnlyCandidatesPreferHintMatches();
  testMenuEntryPropertiesAndRemoval();
  testBestPixmapIsLargestValid();
  return 0;
}
