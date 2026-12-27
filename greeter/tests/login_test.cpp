#include "login/config.h"
#include "login/config_file.h"
#include "login/discovery.h"
#include "login/greetd_client.h"
#include "login/handoff.h"
#include "login/shared.h"
#include "pollen-desktop-ipc/login.h"
#include "render/codecs/image_encoder.h"
#include "tests/test_check.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <glib/gstdio.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using greeter::LoginConfig;
  using greeter::Message;
  using greeter::Session;
  using nlohmann::json;
  namespace fs = std::filesystem;

  constexpr auto kSuccess = R"({"type":"success"})";
  constexpr auto kSecret = R"({"type":"auth_message","auth_message_type":"secret","auth_message":"Password:"})";
  constexpr auto kCancel = R"({"type":"cancel_session"})";
  const Session kSession{
      .id = "one",
      .name = "One",
      .cmd = {"wm", "two words"},
      .env = {"XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=one"}
  };

  void accounts() {
    char passwd[] = "root:x:0:0::/:/bin/sh\nservice:x:999:42::/:/bin/sh\n"
                    "greeter:x:1000:1000::/:/bin/sh\nlocal-greeter:x:1001:1001::/:/bin/sh\n"
                    "blocked:x:1002:1002::/:/usr/sbin/nologin\nother:x:1003:1003::/:/bin/false\n"
                    "dynamic:x:62000:62000::/:/bin/sh\n";
    auto* file = ::fmemopen(passwd, sizeof(passwd) - 1, "r");
    TEST_CHECK(file);
    TEST_CHECK(greeter::discovery::accounts(file, 1001).empty());
    std::fclose(file);
    char interactive[] =
        "z:x:1200:1200::/missing:/bin/sh\na:x:1000:1000::/missing:/bin/bash\nz:x:1300:1300::/missing:/bin/sh\n";
    file = ::fmemopen(interactive, sizeof(interactive) - 1, "r");
    TEST_CHECK(file);
    const auto found = greeter::discovery::accounts(file, 1001);
    TEST_CHECK(found.size() == 2);
    TEST_CHECK(found[0].name == "a" && found[0].uid == 1000);
    TEST_CHECK(found[1].name == "z" && found[1].uid == 1200);
    std::fclose(file);
  }

  constexpr auto kPrivateFile = fs::perms::owner_read | fs::perms::owner_write;

  void writePrivate(const fs::path& file, std::string_view contents) {
    std::ofstream stream(file);
    stream << contents;
    stream.close();
    TEST_CHECK(stream.good());
    fs::permissions(file, kPrivateFile);
  }

  GBytes* snapshotBytes(const pollen::login::Source& source) {
    g_autofd int fd = pollen::login::snapshot(source, nullptr);
    TEST_CHECK(fd >= 0);
    TEST_CHECK((fcntl(fd, F_GET_SEALS) & pollen::login::seals) == pollen::login::seals);
    g_autoptr(GMappedFile) mapping = g_mapped_file_new_from_fd(fd, FALSE, nullptr);
    TEST_CHECK(mapping);
    return g_mapped_file_get_bytes(mapping);
  }

  void handoffFrames() {
    greeter::Appearance appearance;
    appearance.colors.emplace().surface = rgba(0, 0, 0, 1);
    appearance.fallback.color = rgba(1, 0, 0, 1);
    const std::uint8_t rgbaBytes[] = {0, 255, 0, 128, 255, 0, 0, 0};
    auto data = std::shared_ptr<GBytes>(g_bytes_new(rgbaBytes, sizeof(rgbaBytes)), g_bytes_unref);
    appearance.wallpapers["DP-1"].pixels = std::make_shared<greeter::Pixels>(2, 1, data);
    appearance.wallpapers["HDMI-A-1"].image = "/missing-wallpaper";
    appearance.wallpapers[std::string(64, 'x')].color = rgba(1, 1, 1, 1);
    auto* out = std::tmpfile();
    TEST_CHECK(out && greeter::writeHandoff(appearance, out));
    std::rewind(out);
    const auto read = [out](std::string_view connector, std::initializer_list<std::uint32_t> expected) {
      char name[64]{};
      std::uint32_t dimensions[2]{};
      TEST_CHECK(std::fread(name, sizeof(name), 1, out) == 1 && name[63] == 0 && connector == name);
      TEST_CHECK(
          std::fread(dimensions, sizeof(dimensions), 1, out) == 1
          && dimensions[0] == expected.size()
          && dimensions[1] == 1
      );
      for (const auto pixel : expected) {
        std::uint32_t value{};
        TEST_CHECK(std::fread(&value, sizeof(value), 1, out) == 1 && value == pixel);
      }
    };
    read("", {0xffff0000U});
    read("DP-1", {0xff008000U, 0xff000000U});
    read("HDMI-A-1", {0xff000000U});
    TEST_CHECK(std::fgetc(out) == EOF && std::feof(out));
    TEST_CHECK(std::fclose(out) == 0);
  }

  void checkLegacyAppearance(GBytes* bytes) {
    // The first field of the current metadata is the entire original snapshot metadata.
    namespace wire = pollen::login;
    wire::Header header{};
    const auto* raw = static_cast<const std::uint8_t*>(g_bytes_get_data(bytes, nullptr));
    std::memcpy(&header, raw, sizeof(header));
    g_autoptr(GBytes) metadata = g_bytes_new_from_bytes(bytes, sizeof(header), header.metadataSize);
    g_autoptr(GVariant) packet =
        g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE(wire::signature), metadata, FALSE));
    g_autoptr(GVariant) old = g_variant_get_child_value(packet, 0);
    const auto start = sizeof(header) + header.metadataSize;
    const auto length = g_bytes_get_size(bytes) - start;
    header = {.version = 1, .metadataSize = static_cast<std::uint32_t>(g_variant_get_size(old))};
    std::vector<std::uint8_t> original(sizeof(header) + header.metadataSize + length);
    std::memcpy(original.data(), &header, sizeof(header));
    g_variant_store(old, original.data() + sizeof(header));
    std::memcpy(original.data() + sizeof(header) + header.metadataSize, raw + start, length);
    g_autoptr(GBytes) legacy = g_bytes_new_static(original.data(), original.size());
    const auto parsed = greeter::Shared::parse(legacy);
    TEST_CHECK(parsed && parsed->uid == getuid() && parsed->appearance.panel.opacity == 1.0F);
    TEST_CHECK(parsed->appearance.wallpaper("DP-1").pixels);
  }

  void sharedAppearance(const fs::path& root) {
    using greeter::Shared;
    const auto owner = getuid();
    const auto dir = root / "published";
    const auto config = root / "admin.toml";
    const auto original = root / "personal.png";
    const std::array<std::uint8_t, 4> pixel{37, 91, 42, 255};
    const auto image = encodePng(pixel.data(), 1, 1);
    writePrivate(original, {reinterpret_cast<const char*>(image.data()), image.size()});
    pollen::login::Source input{
        .light = true,
        .family = "DejaVu Serif",
        .size = 17,
        .panel = {0.55F, false},
        .rounding = 0.5,
        .time = "%H:%M",
        .date = "%A",
        .wallpapers = {{"", original}, {"DP-1", original}, {"DP-2", "color:#123456"}, {"DP-3", ""}}
    };
    for (const auto& [role, token] : kColorRoleTokens) {
      input.colors[std::string(token)] =
          role == ColorRole::OnPrimary || role == ColorRole::OnSurface ? "#FFFFFFFF" : "#000000FF";
    }
    g_autoptr(GBytes) bytes = snapshotBytes(input);
    checkLegacyAppearance(bytes);
    const auto size = g_bytes_get_size(bytes);
    TEST_CHECK(
        !std::string_view(static_cast<const char*>(g_bytes_get_data(bytes, nullptr)), size).contains(original.string())
    );
    g_autoptr(GBytes) truncated = g_bytes_new_from_bytes(bytes, 0, size - 1);
    TEST_CHECK(!Shared::parse(truncated));
    TEST_CHECK(Shared::replace(dir, owner, bytes));
    auto invalidPanel = input;
    invalidPanel.panel.opacity = 1.1F;
    g_autoptr(GBytes) invalidOpacity = snapshotBytes(invalidPanel);
    TEST_CHECK(!Shared::parse(invalidOpacity));

    const auto frames = [](unsigned count, unsigned width, unsigned hot) {
      g_autoptr(GVariantBuilder) rows = g_variant_builder_new(G_VARIANT_TYPE(pollen::login::pointerSignature));
      for (unsigned i = 0; i < count; ++i) {
        const std::uint32_t argb = 0xff123456;
        auto* pixels = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, &argb, sizeof(argb), 1);
        g_variant_builder_add(rows, "(uuuu@ay)", width, 1U, hot, 0U, pixels);
      }
      return g_variant_ref_sink(g_variant_builder_end(rows));
    };
    g_autoptr(GVariant) pointer = frames(3, 1, 0);
    g_autoptr(GVariant) wrongHotspot = frames(3, 1, 1);
    g_autoptr(GVariant) wrongLength = frames(3, 2, 0);
    g_autoptr(GVariant) wrongCount = frames(2, 1, 0);
    g_autoptr(GVariant) empty = frames(0, 0, 0);
    TEST_CHECK(!Shared::writePointer(dir, owner + 1, pointer));
    TEST_CHECK(Shared::writePointer(dir, owner, pointer));
    TEST_CHECK(!Shared::writePointer(dir, owner, wrongHotspot));
    TEST_CHECK(!Shared::writePointer(dir, owner, wrongLength));
    TEST_CHECK(!Shared::writePointer(dir, owner, wrongCount));
    TEST_CHECK(Shared::readPointer(dir, owner + 1).empty());
    TEST_CHECK(LoginConfig::load(config, owner, {}, {}, dir).pointer.size() == 3);
    TEST_CHECK(Shared::writePointer(dir, owner, empty) && Shared::readPointer(dir, owner).empty());
    TEST_CHECK(Shared::writePointer(dir, owner, pointer));
    const auto displays = [](bool enabled, double scale, const char* second = "HDMI-A-1") {
      GVariantBuilder rows;
      g_variant_builder_init(&rows, G_VARIANT_TYPE(pollen::login::displaySignature));
      g_variant_builder_add(&rows, "(ssbiiiiidi)", "DP-1", "Panel", enabled, -864, 0, 1920, 1080, 59940, scale, 1);
      g_variant_builder_add(&rows, "(ssbiiiiidi)", second, "", FALSE, 0, 0, 0, 0, 0, 1.0, 0);
      return g_variant_ref_sink(g_variant_builder_end(&rows));
    };
    const auto layout = dir / "outputs.toml";
    g_autoptr(GVariant) saved = displays(true, 1.25);
    g_autoptr(GVariant) disabled = displays(false, 1.25);
    g_autoptr(GVariant) invalidScale = displays(true, 10.0);
    g_autoptr(GVariant) duplicate = displays(true, 1.0, "DP-1");
    TEST_CHECK(!Shared::writeDisplays(dir, owner + 1, saved));
    TEST_CHECK(Shared::writeDisplays(dir, owner, saved));
    TEST_CHECK(!Shared::writeDisplays(dir, owner, disabled));
    TEST_CHECK(!Shared::writeDisplays(dir, owner, invalidScale));
    TEST_CHECK(!Shared::writeDisplays(dir, owner, duplicate));
    TEST_CHECK(Shared::replace(dir, owner, bytes));
    std::ifstream layoutFile(layout);
    std::string contents{std::istreambuf_iterator<char>(layoutFile), {}};
    TEST_CHECK(contents.contains("refresh_mhz = 59940") && contents.contains("scale = 1.25"));
    TEST_CHECK(contents.contains("HDMI-A-1") && contents.contains("enabled = false"));
    TEST_CHECK(Shared::readPointer(dir, owner).size() == 3);
    TEST_CHECK(Shared::replace(dir, owner, bytes, true) && !fs::exists(layout));
    TEST_CHECK(!fs::exists(dir / "pointer"));
    TEST_CHECK(Shared::writePointer(dir, owner, pointer));
    TEST_CHECK(Shared::writeDisplays(dir, owner, saved));
    fs::remove(original);
    TEST_CHECK(pollen::login::snapshot(input, nullptr) < 0);
    writePrivate(original, "invalid");
    TEST_CHECK(pollen::login::snapshot(input, nullptr) < 0);
    const auto load = [&] { return LoginConfig::load(config, owner, {}, {}, dir).appearance; };
    const auto shared = load();
    TEST_CHECK(shared.panel == input.panel);
    TEST_CHECK(shared.light && shared.colors && !shared.randomMask);
    TEST_CHECK(shared.fontFamily == input.family && shared.fontSize == 17 && shared.cornerRadiusScale == 0.5F);
    TEST_CHECK(shared.timeFormat == input.time && shared.dateFormat == input.date);
    const auto pixels = shared.wallpaper("other").pixels;
    TEST_CHECK(pixels && pixels == shared.wallpaper("DP-1").pixels && pixels->width == 1 && pixels->height == 1);
    TEST_CHECK(std::memcmp(g_bytes_get_data(pixels->rgba.get(), nullptr), pixel.data(), pixel.size()) == 0);
    TEST_CHECK(shared.wallpaper("DP-2").color == hex("#123456") && shared.wallpaper("DP-3").empty());

    writePrivate(config, R"([appearance]
      password_style="random"
      theme_mode="dark"
      font_size=16
      time_format="%H"
      wallpaper.path="color:#342516"
      wallpapers.DP-1.path="color:#eeeeee"
    )");
    const auto admin = load();
    TEST_CHECK(!admin.light && !admin.colors && admin.randomMask);
    TEST_CHECK(admin.fontSize == 16 && admin.fontFamily == input.family && admin.timeFormat == "%H");
    TEST_CHECK(admin.wallpaper("DP-2").color == hex("#342516") && admin.wallpaper("DP-1").color == hex("#eeeeee"));

    input.wallpapers = {{"", "color:#333333"}};
    input.colors["primary"] = "#FFFFFFFF";
    g_autoptr(GBytes) unreadable = snapshotBytes(input);
    TEST_CHECK(!Shared::parse(unreadable));
    input.colors["primary"] = "#000000FF";
    input.size = 1000;
    g_autoptr(GBytes) invalid = snapshotBytes(input);
    TEST_CHECK(!Shared::parse(invalid));
    TEST_CHECK(!Shared::read(dir, owner + 1));
    fs::permissions(dir / "appearance", fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(!Shared::read(dir, owner));
    fs::permissions(dir, fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(!Shared::replace(dir, owner, bytes));
    fs::permissions(dir, fs::perms::owner_all);
    TEST_CHECK(Shared::replace(dir, owner, nullptr));
    TEST_CHECK(!fs::exists(dir / "pointer"));
    TEST_CHECK(!fs::exists(dir / "appearance") && !fs::exists(layout) && load().fontFamily.empty());
  }

  void loginAppearance(const fs::path& root) {
    const auto dir = root / "appearance";
    const auto config = dir / "config.toml";
    const auto installed = root / "backgrounds/pollen/2027";
    fs::create_directory(dir);
    fs::permissions(dir, fs::perms::owner_all);
    const auto load = [&] { return LoginConfig::load(config, ::getuid(), {}).appearance; };
    const auto plain = load();
    TEST_CHECK(!plain.light && !plain.colors && !plain.randomMask && plain.fallback.empty());

    fs::create_directories(installed);
    const auto dark = installed / "sculpted_drift_dark.webp";
    const auto light = installed / "sculpted_drift_light.webp";
    writePrivate(dark, "dark");
    writePrivate(light, "light");
    TEST_CHECK(load().fallback.image == dark);
    constexpr std::string_view settings = R"(
      [appearance]
      theme_mode = "light"
      font_family = "DejaVu Serif"
      font_size = 18
      corner_radius_scale = 0.75
      time_format = "%I:%M %p"
      date_format = "%A"
      password_style = "random"
      wallpaper.path = "color:#132435"
      wallpapers.DP-1.path = "color:#abcdef"
      wallpapers.HDMI-A-1.path = "/dev/zero"
      wallpapers.invalid = 1
      [appearance.palette]
      primary = "#693492"
      on_primary = "#ffffff"
      secondary = "#655675"
      on_secondary = "#ffffff"
      tertiary = "#7a5455"
      on_tertiary = "#ffffff"
      error = "#aa0000"
      on_error = "#ffffff"
      surface = "#ffffff"
      on_surface = "#181919"
      surface_container = "#eeefff"
      on_surface_variant = "#444444"
      outline_variant = "#aaaaaa"
      shadow = "#111111"
    )";
    writePrivate(config, settings);
    const auto custom = load();
    TEST_CHECK(custom.light && custom.colors && custom.colors->primary == hex("#693492"));
    TEST_CHECK(custom.fontFamily == "DejaVu Serif" && custom.fontSize == 18);
    TEST_CHECK(custom.cornerRadiusScale == 0.75F && custom.randomMask);
    TEST_CHECK(custom.timeFormat == "%I:%M %p" && custom.dateFormat == "%A");
    TEST_CHECK(custom.wallpaper("DP-1").color == hex("#abcdef"));
    TEST_CHECK(custom.wallpaper("HDMI-A-1").color == hex("#132435"));
    TEST_CHECK(custom.wallpaper("other").color == hex("#132435"));
    TEST_CHECK(custom.wallpapers.size() == 1);
    fs::permissions(config, fs::perms::group_write, fs::perm_options::add);
    TEST_CHECK(!load().light && load().fallback.image == dark);

    // A malformed color or unreadable button must fall back to the full built-in palette.
    for (const auto* primary : {"#fff   ", "#nothex", "#ffffff"}) {
      auto rejected = std::string(settings);
      rejected.replace(settings.find("#693492"), 7, primary);
      writePrivate(config, rejected);
      const auto fallback = load();
      TEST_CHECK(fallback.light && !fallback.colors && fallback.fontSize == 18);
    }

    writePrivate(config, R"(
      [appearance]
      theme_mode = "light"
      wallpaper.path = "relative.png"
      password_style = "invalid"
      corner_radius_scale = nan
      font_size = 9999
      font_family = "bad\u0000name"
      palette.primary = "#ff0000"
    )");
    const auto invalid = load();
    TEST_CHECK(invalid.light && !invalid.colors && invalid.fallback.image == light);
    TEST_CHECK(!invalid.randomMask && invalid.cornerRadiusScale == 1.0F);
    TEST_CHECK(invalid.fontSize == plain.fontSize && invalid.fontFamily.empty());
    const auto photo = dir / "picture.jpg";
    writePrivate(photo, "custom");
    writePrivate(config, "appearance.wallpaper.path = \"" + photo.string() + "\"");
    TEST_CHECK(load().fallback.image == photo);
    fs::permissions(photo, fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(load().fallback.image == dark);
    writePrivate(config, "[appearance");
    TEST_CHECK(load().fallback.image == dark);
  }

  void sessions(const fs::path& root) {
    const fs::path dirs[]{root / "local", root / "system"};
    for (const auto& dir : dirs) {
      TEST_CHECK(fs::create_directory(dir));
      fs::permissions(dir, fs::perms::owner_all);
    }
    const auto add = [](const fs::path& file, std::string_view body) {
      writePrivate(file, "[Desktop Entry]\nType=Application\nName=Window Manager\n" + std::string(body) + "\n");
    };
    constexpr auto usable = "Exec=/proc/self/exe";
    add(dirs[1] / "hidden.desktop", usable);
    add(dirs[0] / "hidden.desktop", "Hidden=true");
    add(dirs[1] / "nodisplay.desktop", "Exec=/proc/self/exe\nNoDisplay=true");
    add(dirs[1] / "other.txt", usable);
    add(dirs[1] / "missing.desktop", "Exec=/missing/program");
    add(dirs[1] / "try.desktop", "Exec=/proc/self/exe\nTryExec=/missing/program");
    add(dirs[1] / "badquote.desktop", "Exec=/proc/self/exe \"no end");
    add(dirs[1] / "pipe.desktop", "Exec=/proc/self/exe | other");
    add(dirs[1] / "code.desktop", "Exec=/proc/self/exe %Q");
    add(dirs[1] / "embedded.desktop", "Exec=/proc/self/exe --list=%F");
    add(dirs[1] / "empty.desktop", "Exec=%U");
    add(dirs[1] / "writable.desktop", usable);
    fs::permissions(dirs[1] / "writable.desktop", fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(greeter::discovery::scan(dirs, ::getuid()).empty());
    add(dirs[1] / "chosen.desktop", usable);
    const auto chosen = dirs[0] / "chosen.desktop";
    add(chosen,
        "Exec=/proc/self/exe \"two words\" \"\" 100%% %c %i %k "
        "%U\nTryExec=/proc/self/exe\nIcon=wm\nDesktopNames=WM;Other;");
    auto found = greeter::discovery::scan(dirs, ::getuid());
    TEST_CHECK(found.size() == 1);
    TEST_CHECK(found[0].id == "chosen" && found[0].name == "Window Manager");
    TEST_CHECK(
        found[0].cmd
        == std::vector<std::string>{
            "/proc/self/exe", "two words", "", "100%", "Window Manager", "--icon", "wm", chosen.string()
        }
    );
    TEST_CHECK(
        found[0].env
        == std::vector<std::string>{
            "XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=chosen", "XDG_CURRENT_DESKTOP=WM:Other"
        }
    );
    add(dirs[1] / "same-name.desktop", usable);
    found = greeter::discovery::scan(dirs, ::getuid());
    TEST_CHECK(found.size() == 2 && found[1].id == "same-name");
    TEST_CHECK(found[1].env == std::vector<std::string>{"XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=same-name"});
  }

  void greeterConfig(const fs::path& root) {
    const auto config = root / "greeter-etc/config.toml";
    const auto state = root / "runtime-state";
    const auto packaged = root / "package-state";
    const auto home = root / "greeter-home";
    const auto uid = ::getuid();
    const auto read = [&] { return greeter::ConfigFile::read(config, uid); };
    const auto load = [&] { return LoginConfig::load(config, uid, home, packaged); };
    const Session available[]{{.id = "pollen"}, {.id = "umbriel"}};
    TEST_CHECK(read().has_value());
    for (const auto& dir : {config.parent_path(), packaged, home}) {
      TEST_CHECK(fs::create_directory(dir));
      fs::permissions(dir, fs::perms::owner_all);
    }
    const auto defaults = read();
    TEST_CHECK(defaults && defaults->user.empty() && defaults->stateDir.empty());
    writePrivate(config, "[appearance]\nfont_size = 16\n");
    TEST_CHECK(load().sessions.remember(1000, "pollen"));
    TEST_CHECK(fs::exists(packaged / "1000.session"));

    writePrivate(
        config,
        "[greeter]\nuser = '_login-ui'\nstate_dir = '"
            + state.string()
            + "/'\n[session]\ndefault = 'umbriel'\n[appearance]\nfont_size = 18\n"
    );
    fs::permissions(config, fs::perms::group_read | fs::perms::others_read, fs::perm_options::add);
    const auto overrides = read();
    TEST_CHECK(overrides && overrides->user == "_login-ui" && overrides->stateDir == state);
    const auto login = load();
    TEST_CHECK(login.appearance.fontSize == 18 && login.sessions.select(available, 1000) == 1);
    TEST_CHECK(!login.sessions.remember(1000, "pollen") && !fs::exists(state));
    TEST_CHECK(fs::create_directory(state));
    fs::permissions(state, fs::perms::owner_all);
    TEST_CHECK(login.sessions.remember(1000, "pollen"));
    TEST_CHECK(fs::exists(state / "1000.session") && load().sessions.select(available, 1000) == 0);
    fs::permissions(state, fs::perms::group_read, fs::perm_options::add);
    TEST_CHECK(!load().sessions.remember(1001, "umbriel") && !fs::exists(packaged / "1001.session"));
    TEST_CHECK(fs::is_empty(home));

    for (const auto* invalid : {
             "[greeter",
             "greeter = 1",
             "greeter.usr = 'typo'",
             "greeter.user = 1",
             "greeter.user = ''",
             "greeter.user = 'root'",
             "greeter.user = 'a/b'",
             "greeter.user = '123'",
             "greeter.state_dir = 1",
             "greeter.state_dir = 'relative'",
             "greeter.state_dir = '/tmp/../other'",
             "greeter.state_dir = '/'",
             "greeter.state_dir = '/var/lib/pollen-login-appearance/'",
         }) {
      writePrivate(config, invalid);
      TEST_CHECK(!read());
    }
    writePrivate(config, std::string(65537, ' '));
    TEST_CHECK(!read());
    writePrivate(config, "greeter.user = 'other'\n");
    TEST_CHECK(!greeter::ConfigFile::read(config, uid + 1));
    fs::permissions(config, fs::perms::group_write, fs::perm_options::add);
    TEST_CHECK(!read() && !load().sessions.remember(1001, "pollen"));
    fs::permissions(config, kPrivateFile);
    fs::permissions(config.parent_path(), fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(!read());
    fs::permissions(config.parent_path(), fs::perms::owner_all);
    fs::rename(config, root / "saved-config");
    fs::create_symlink(root / "saved-config", config);
    TEST_CHECK(!read());
  }

  void preferences(const fs::path& root) {
    const auto uid = ::getuid();
    const auto home = root / "home";
    const auto config = root / "admin/config.toml";
    const fs::path dirs[]{root / "available"};
    for (const auto& dir : {home, config.parent_path(), dirs[0]}) {
      TEST_CHECK(fs::create_directory(dir));
      fs::permissions(dir, fs::perms::owner_all);
    }
    const auto add = [&](const char* file, const char* name) {
      writePrivate(dirs[0] / file, std::string("[Desktop Entry]\nType=Application\nExec=/proc/self/exe\nName=") + name);
    };
    add("mango.desktop", "Mango");
    add("niri.desktop", "Niri");
    add("pollen.desktop", "Pollen");
    add("umbriel.desktop", "Umbriel");
    auto available = greeter::discovery::scan(dirs, uid);
    TEST_CHECK(available.size() == 4);
    {
      const auto state = root / "greeter-state";
      const auto dedicated = LoginConfig::load(config, uid, home, state).sessions;
      TEST_CHECK(!dedicated.remember(1000, "niri"));
      TEST_CHECK(!fs::exists(state) && fs::is_empty(home));
      TEST_CHECK(fs::create_directory(state));
      fs::permissions(state, fs::perms::owner_all);
      TEST_CHECK(dedicated.remember(1000, "niri"));
      TEST_CHECK(fs::is_regular_file(state / "1000.session") && fs::is_empty(home));
      TEST_CHECK(LoginConfig::load(config, uid, {}, state).sessions.select(available, 1000) == 1);
      fs::permissions(state, fs::perms::owner_all | fs::perms::group_read);
      TEST_CHECK(!dedicated.remember(1000, "mango") && dedicated.select(available, 1000) == 2);
      fs::permissions(state, fs::perms::owner_all);
      fs::rename(state, root / "saved-state");
      fs::create_directory_symlink(root / "saved-state", state);
      TEST_CHECK(!dedicated.remember(1000, "mango") && fs::is_empty(home));
    }
    const auto load = [&] { return LoginConfig::load(config, uid, home).sessions; };
    const auto initial = load();
    TEST_CHECK(initial.select(available, 1000) == 2);
    TEST_CHECK(initial.select({}, 1000) == 0);
    TEST_CHECK(fs::is_empty(home));

    constexpr auto policy = "[session]\ndefault = \"umbriel\"\n";
    writePrivate(config, policy);
    const auto configured = load();
    TEST_CHECK(configured.select(available, 1000) == 3);
    TEST_CHECK(configured.remember(1000, "niri"));
    TEST_CHECK(configured.remember(1200, "mango"));
    const auto state = home / ".local/state/pollen-greeter";
    const auto file = state / "1000.session";
    TEST_CHECK(fs::status(state).permissions() == fs::perms::owner_all);
    TEST_CHECK(fs::status(file).permissions() == kPrivateFile);
    TEST_CHECK(fs::file_size(file) == 4);
    const auto saved = load();
    TEST_CHECK(saved.select(available, 1000) == 1);
    TEST_CHECK(saved.select(available, 1200) == 0);
    TEST_CHECK(saved.select(available, std::nullopt) == 3);
    fs::last_write_time(file, fs::last_write_time(file) - std::chrono::hours(1));
    const auto modified = fs::last_write_time(file);
    TEST_CHECK(saved.remember(1000, "niri") && fs::last_write_time(file) == modified);

    add("mango.desktop", "Bureau");
    add("niri.desktop", "Bureau");
    add("umbriel.desktop", "Environnement");
    available = greeter::discovery::scan(dirs, uid);
    TEST_CHECK(available[saved.select(available, 1000)].id == "niri");
    TEST_CHECK(available[saved.select(available, std::nullopt)].id == "umbriel");
    writePrivate(dirs[0] / "niri.desktop", "[Desktop Entry]\nHidden=true\n");
    available = greeter::discovery::scan(dirs, uid);
    TEST_CHECK(available[saved.select(available, 1000)].id == "umbriel");
    writePrivate(config, "[session]\ndefault = \"missing\"\n");
    TEST_CHECK(available[load().select(available, 1000)].id == "pollen");
    fs::remove(dirs[0] / "pollen.desktop");
    available = greeter::discovery::scan(dirs, uid);
    TEST_CHECK(available[load().select(available, 1000)].id == "umbriel");
    fs::remove(dirs[0] / "umbriel.desktop");
    available = greeter::discovery::scan(dirs, uid);
    TEST_CHECK(available[load().select(available, 1000)].id == "mango");
  }

  void unsafePreferences(const fs::path& root) {
    const auto uid = ::getuid();
    const auto home = root / "private";
    const auto config = root / "policy/config.toml";
    TEST_CHECK(fs::create_directory(home) && fs::create_directory(config.parent_path()));
    fs::permissions(home, fs::perms::owner_all);
    fs::permissions(config.parent_path(), fs::perms::owner_all);
    const Session available[]{{.id = "niri"}, {.id = "pollen"}, {.id = "umbriel"}};
    const auto load = [&] { return LoginConfig::load(config, uid, home).sessions; };
    for (const auto* bad :
         {"", "[session", "session.default = 0", "session.default = \"\"", "session.default = \"Umbriel\"",
          "session.default = \"umbriel.desktop\""}) {
      writePrivate(config, bad);
      TEST_CHECK(load().select(available, 1000) == 1);
    }
    constexpr auto policy = "session.default = \"umbriel\"\n";
    writePrivate(config, policy + std::string(65536, ' '));
    TEST_CHECK(load().select(available, 1000) == 1);
    writePrivate(config, policy);
    TEST_CHECK(LoginConfig::load(config, uid + 1, home).sessions.select(available, 1000) == 1);
    fs::permissions(config, fs::perms::group_write, fs::perm_options::add);
    TEST_CHECK(load().select(available, 1000) == 1);
    fs::permissions(config, kPrivateFile);
    fs::permissions(config.parent_path(), fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(load().select(available, 1000) == 1);
    fs::permissions(config.parent_path(), fs::perms::owner_all);
    fs::create_directory_symlink(config.parent_path(), root / "linked-policy");
    TEST_CHECK(LoginConfig::load(root / "linked-policy/config.toml", uid, home).sessions.select(available, 1000) == 1);
    fs::rename(config, root / "target");
    fs::create_symlink(root / "target", config);
    TEST_CHECK(load().select(available, 1000) == 1);
    fs::remove(config);
    TEST_CHECK(::mkfifo(config.c_str(), 0600) == 0);
    TEST_CHECK(load().select(available, 1000) == 1);
    fs::remove(config);
    fs::rename(root / "target", config);

    const auto missing = root / "absent";
    for (const auto& path : {fs::path{}, fs::path("relative"), missing}) {
      const auto disabled = LoginConfig::load(config, uid, path).sessions;
      TEST_CHECK(disabled.select(available, 1000) == 2);
      TEST_CHECK(!disabled.remember(1000, "niri"));
    }
    TEST_CHECK(!fs::exists(missing));
    const auto prefs = load();
    TEST_CHECK(!prefs.remember(1000, "../niri") && fs::is_empty(home));
    TEST_CHECK(prefs.remember(1000, "niri"));
    const auto state = home / ".local/state/pollen-greeter";
    const auto file = state / "1000.session";
    for (const auto& bad :
         {std::string{}, std::string("niri\n"), std::string("niri\0", 5), std::string("\xff"), std::string(256, 'x')}) {
      writePrivate(file, bad);
      TEST_CHECK(prefs.select(available, 1000) == 2);
      TEST_CHECK(!prefs.remember(1000, bad));
    }
    TEST_CHECK(prefs.remember(1000, "niri"));
    const auto rejected = [&] {
      TEST_CHECK(prefs.select(available, 1000) == 2);
      TEST_CHECK(!prefs.remember(1000, "pollen"));
    };
    fs::permissions(file, fs::perms::owner_read);
    rejected();
    fs::permissions(file, kPrivateFile | fs::perms::group_read);
    rejected();
    fs::permissions(file, kPrivateFile);
    fs::permissions(state, fs::perms::owner_read | fs::perms::owner_exec);
    rejected();
    fs::permissions(state, fs::perms::owner_all | fs::perms::others_exec);
    rejected();
    fs::permissions(state, fs::perms::owner_all);
    fs::permissions(home, fs::perms::owner_all | fs::perms::group_write);
    rejected();
    fs::permissions(home, fs::perms::owner_all);

    fs::rename(home / ".local", home / "saved");
    fs::create_directory_symlink(home / "saved", home / ".local");
    rejected();
    fs::remove(home / ".local");
    fs::rename(home / "saved", home / ".local");
    fs::rename(file, home / "target");
    fs::create_symlink(home / "target", file);
    rejected();
    TEST_CHECK(fs::is_symlink(file));
    fs::remove(file);
    TEST_CHECK(::mkfifo(file.c_str(), 0600) == 0);
    rejected();
    TEST_CHECK(fs::is_fifo(file));
    fs::remove(file);
    fs::rename(home / "target", file);
    TEST_CHECK(prefs.select(available, 1000) == 0);
  }

  struct Peer {
    std::vector<std::pair<Message, std::string>> events;
    greeter::GreetdClient client{[this](Message kind, std::string_view text) { events.emplace_back(kind, text); }};
    int fd = -1;

    explicit Peer(int listener) {
      TEST_CHECK(client.start("manual@example", kSession));
      fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      TEST_CHECK(fd >= 0);
      TEST_CHECK(request() == json{{"type", "create_session"}, {"username", "manual@example"}});
      TEST_CHECK(client.pollTimeoutMs() > 0 && client.pollTimeoutMs() <= 60000);
    }
    ~Peer() {
      if (fd >= 0) {
        ::close(fd);
      }
    }

    pollfd interests() {
      std::vector<pollfd> fds;
      client.addPollFds(fds);
      TEST_CHECK(fds.size() == 1);
      return fds.front();
    }

    void step() {
      std::vector<pollfd> fds{{-1, 0, 0}};
      const auto start = client.addPollFds(fds);
      TEST_CHECK(::poll(fds.data(), fds.size(), 1000) == 1);
      client.dispatch(fds, start);
    }

    json request() {
      std::string frame;
      std::array<char, 65536> bytes;
      do {
        TEST_CHECK(interests().events & POLLOUT);
        step();
        for (;;) {
          const auto n = ::recv(fd, bytes.data(), bytes.size(), 0);
          if (n <= 0) {
            break;
          }
          frame.append(bytes.data(), static_cast<std::size_t>(n));
        }
      } while (interests().events & POLLOUT);
      std::uint32_t length;
      TEST_CHECK(frame.size() >= sizeof(length));
      std::memcpy(&length, frame.data(), sizeof(length));
      TEST_CHECK(frame.size() == sizeof(length) + length);
      return json::parse(std::string_view(frame).substr(sizeof(length)), nullptr, false);
    }

    void send(std::string_view bytes) {
      TEST_CHECK(::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(bytes.size()));
      step();
    }
    void header(std::uint32_t length) {
      const std::string_view bytes(reinterpret_cast<const char*>(&length), sizeof(length));
      send(bytes.substr(0, 1));
      send(bytes.substr(1));
    }
    void reply(std::string_view payload) {
      header(static_cast<std::uint32_t>(payload.size()));
      send(payload.substr(0, 1));
      if (payload.size() > 1) {
        send(payload.substr(1));
      }
    }
    void expect(Message kind, std::string_view text = {}) {
      TEST_CHECK(events.size() == 1 && events[0].first == kind && events[0].second == text);
      events.clear();
    }
  };

  void conversation(int listener) {
    Peer peer(listener);
    TEST_CHECK(!peer.client.answer("early"));
    peer.reply(R"({"type":"auth_message","auth_message_type":"info","auth_message":"Welcome"})");
    peer.expect(Message::Info, "Welcome");
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}});
    peer.reply(R"({"type":"auth_message","auth_message_type":"error","auth_message":"Notice"})");
    peer.expect(Message::Error, "Notice");
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}});
    peer.reply(R"({"type":"auth_message","auth_message_type":"visible","auth_message":"OTP:"})");
    peer.expect(Message::Visible, "OTP:");
    TEST_CHECK(peer.client.answer({}));
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}, {"response", ""}});
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    TEST_CHECK(peer.client.pollTimeoutMs() == -1 && !(peer.interests().events & POLLOUT));
    const int small = 4096;
    TEST_CHECK(::setsockopt(peer.interests().fd, SOL_SOCKET, SO_SNDBUF, &small, sizeof(small)) == 0);
    const auto answer = std::string(65536, 'a') + "\"\\\n\tést";
    TEST_CHECK(peer.client.answer(answer));
    TEST_CHECK(!peer.client.answer("duplicate"));
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}, {"response", answer}});
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty());
    TEST_CHECK(peer.request() == json{{"type", "start_session"}, {"cmd", kSession.cmd}, {"env", kSession.env}});
    TEST_CHECK(peer.client.starting() && peer.events.empty());
    peer.client.cancel();
    TEST_CHECK(!peer.client.start("second", kSession));
    peer.reply(kSuccess);
    peer.expect(Message::Success);
    TEST_CHECK(peer.client.pollTimeoutMs() == -1);
  }

  void cancellation(int listener) {
    {
      Peer pending(listener);
      pending.reply(kSuccess);
      TEST_CHECK(pending.events.empty() && !pending.client.starting());
      pending.client.cancel();
      TEST_CHECK(pending.request() == json::parse(kCancel));
      pending.reply(kSuccess);
      TEST_CHECK(pending.events.empty());
    }
    Peer peer(listener);
    peer.client.cancel();
    const Session other{.id = "other", .cmd = {"other"}, .env = {"XDG_SESSION_DESKTOP=other"}};
    TEST_CHECK(peer.client.start("another", other));
    TEST_CHECK(!(peer.interests().events & POLLOUT));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty() && peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "create_session"}, {"username", "another"}});
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    TEST_CHECK(peer.client.answer("unsent"));
    peer.client.cancel();
    TEST_CHECK(peer.request() == json::parse(kCancel));
    TEST_CHECK(peer.client.start("another", other));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "create_session"}, {"username", "another"}});
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "start_session"}, {"cmd", other.cmd}, {"env", other.env}});
    peer.reply(R"({"type":"error","error_type":"error","description":"cannot start"})");
    peer.expect(Message::Failed);
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty() && peer.client.pollTimeoutMs() == -1);
  }

  void retry(int listener) {
    Peer peer(listener);
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    // A peer can also echo an answer in a failure description. Neither direction may be logged.
    int capture[2];
    TEST_CHECK(::pipe2(capture, O_CLOEXEC | O_NONBLOCK) == 0);
    const int out = ::dup(STDOUT_FILENO);
    const int err = ::dup(STDERR_FILENO);
    TEST_CHECK(out >= 0 && err >= 0);
    TEST_CHECK(::dup2(capture[1], STDOUT_FILENO) >= 0 && ::dup2(capture[1], STDERR_FILENO) >= 0);
    const bool sent = peer.client.answer("sensitive-marker") && peer.request().at("response") == "sensitive-marker";
    peer.reply(R"({"type":"error","error_type":"auth_error","description":"sensitive-marker"})");
    std::fflush(nullptr);
    TEST_CHECK(::dup2(out, STDOUT_FILENO) >= 0 && ::dup2(err, STDERR_FILENO) >= 0);
    ::close(out);
    ::close(err);
    ::close(capture[1]);
    std::string log;
    char bytes[1024];
    for (;;) {
      const auto n = ::read(capture[0], bytes, sizeof(bytes));
      TEST_CHECK(n >= 0);
      if (!n) {
        break;
      }
      log.append(bytes, static_cast<std::size_t>(n));
    }
    ::close(capture[0]);
    TEST_CHECK(sent && !log.contains("sensitive-marker"));
    peer.expect(Message::Failed);
    TEST_CHECK(peer.client.start("retry", kSession));
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request().at("username") == "retry");
    peer.reply(kSuccess);
    TEST_CHECK(peer.request().at("type") == "start_session");
    ::close(std::exchange(peer.fd, -1));
    peer.step();
    peer.expect(Message::Failed);
    TEST_CHECK(peer.client.start("retry", kSession));
    peer.fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    TEST_CHECK(peer.fd >= 0 && peer.request().at("type") == "create_session");
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    peer.client.cancel();
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty());
  }

  void invalidFrames(int listener) {
    for (const auto* data :
         {"{", "null", "{\"type\":\"\xff\"}", R"({"type":"error","type":"success"})",
          R"({"type":"success","extra":true})",
          R"({"type":"auth_message","auth_message_type":"unknown","auth_message":"Password:"})"}) {
      Peer peer(listener);
      peer.reply(data);
      peer.expect(Message::Failed);
    }
    for (const auto size : {0U, 1024U * 1024U + 1}) {
      Peer peer(listener);
      peer.header(size);
      peer.expect(Message::Failed);
    }
    {
      Peer peer(listener);
      peer.reply(kSecret);
      peer.expect(Message::Secret, "Password:");
      TEST_CHECK(!peer.client.answer(std::string_view("abc\0def", 7)));
      TEST_CHECK(peer.request() == json::parse(kCancel));
    }
    {
      Peer peer(listener);
      peer.reply(kSuccess);
      peer.send("x");
      peer.expect(Message::Failed);
    }
    {
      Peer peer(listener);
      peer.reply(kSuccess);
      TEST_CHECK(peer.request().at("type") == "start_session");
      peer.reply(kSecret);
      peer.expect(Message::Failed);
    }
  }
} // namespace

int main() {
  char root[] = "/tmp/pollen-login-XXXXXX";
  TEST_CHECK(::mkdtemp(root));
  TEST_CHECK(::setenv("XDG_DATA_DIRS", root, 1) == 0);
  handoffFrames();
  sharedAppearance(root);
  loginAppearance(root);
  accounts();
  sessions(root);
  greeterConfig(root);
  preferences(root);
  unsafePreferences(root);
  const auto path = fs::path(root) / "greetd";
  TEST_CHECK(::setenv("GREETD_SOCK", path.c_str(), 1) == 0);
  greeter::GreetdClient unavailable([](Message, std::string_view) { TEST_CHECK(false); });
  TEST_CHECK(!unavailable.start("user", kSession));
  const int listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  TEST_CHECK(listener >= 0);
  sockaddr_un addr{.sun_family = AF_UNIX};
  TEST_CHECK(path.native().size() < sizeof(addr.sun_path));
  std::memcpy(addr.sun_path, path.c_str(), path.native().size() + 1);
  TEST_CHECK(::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && ::listen(listener, 1) == 0);
  TEST_CHECK(!unavailable.start("user", {}) && !unavailable.start("", kSession));
  conversation(listener);
  cancellation(listener);
  retry(listener);
  invalidFrames(listener);
  ::close(listener);
  fs::remove_all(root);
}
