#include "app/shell_identity.h"
#include "config/config_service.h"
#include "config/config_validate.h"
#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "i18n/i18n_service.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/community_plugins_json.h"
#include "pollen-desktop-ipc/community_templates.h"
#include "scripting/plugin_browser.h"
#include "scripting/plugin_catalog.h"
#include "scripting/plugin_manager.h"
#include "scripting/plugin_registry.h"
#include "scripting/plugin_source_locks.h"
#include "scripting/plugin_source_paths.h"
#include "test_check.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <poll.h>
#include <semaphore>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
  namespace fs = std::filesystem;
  namespace cmd = pollen::desktop::ipc::cmd;
  namespace wire = pollen::desktop::ipc::community;
  using nlohmann::json;
  using wire::PluginAction;
  using wire::State;

  void writeFile(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path);
    file << text;
    file.close();
    TEST_CHECK(file);
  }

  void recorder(const fs::path& root, std::string_view id = "test/recorder", std::string_view version = "1.0.0") {
    writeFile(root / "recorder/tile.luau", "");
    writeFile(
        root / "recorder/plugin.toml",
        std::format(
            R"(
id = "{}"
name = "Recorder"
version = "{}"
plugin_api = 1
author = "test"
tags = []
icon = "video"
[[widget]]
id = "tile"
entry = "tile.luau"
)",
            id, version
        )
    );
  }

  void checkRecovery(const fs::path& root) {
    using pollen::desktop::config::validateConfigFile;
    recorder(root);
    auto& runtime = scripting::PluginRegistry::instance();
    runtime.setEnabledFilter(std::nullopt);
    runtime.setSources({root});
    runtime.ensureScanned();
    TEST_CHECK(runtime.hasEntry("test/recorder:tile"));
    // Validation builds a separate catalog. It must also respect the temporary choice.
    const auto config = (root / "settings.toml").string();
    writeFile(
        config, "[plugin_settings.\"test/recorder\"]\ncustom = true\n[widget.tile]\ntype = \"test/recorder:tile\"\n"
    );
    TEST_CHECK(!validateConfigFile(config).entries.empty());
    runtime.disableForRun();
    TEST_CHECK(!runtime.hasEntry("test/recorder:tile"));
    runtime.setEnabledFilter(std::nullopt);
    runtime.setSources({root});
    runtime.ensureScanned();
    runtime.scan();
    TEST_CHECK(runtime.entriesOfKind(scripting::PluginEntryKind::Widget).empty());
    TEST_CHECK(validateConfigFile(config).entries.empty());
    writeFile(config, "[widget.tile]\ntype = \"invalid-widget\"\n");
    TEST_CHECK(!validateConfigFile(config).entries.empty());
    scripting::PluginRegistry fresh;
    fresh.setSources({root});
    fresh.ensureScanned();
    TEST_CHECK(fresh.hasEntry("test/recorder:tile"));
  }

  const std::string future = R"(
[[plugin]]
id = "test/future"
name = "Future"
version = "2.0.0"
plugin_api = 2
)";

  void checkRelease() {
    const std::string revision(40, 'a');
    const auto release = std::format(
        R"(
[[plugin.release]]
plugin_api = 1
version = "1.4.0"
rev = "{}"
)",
        revision
    );
    const auto entries = scripting::parseCatalogToml(future + release, std::string(40, 'b'));
    TEST_CHECK(entries.size() == 1);
    const auto& entry = entries.front();
    TEST_CHECK(entry.compatible && entry.heldBack && entry.version == "2.0.0");
    TEST_CHECK(
        entry.resolvedVersion == "1.4.0" && entry.resolvedRevision == revision && entry.resolvedPluginApiVersion == 1
    );
  }

  wire::PluginCatalog catalog(IpcService& ipc, std::optional<bool> refresh = {}) {
    json request{{"cmd", cmd::pluginCatalog}};
    if (refresh) {
      request[wire::kRefreshCatalog] = *refresh;
    }
    const auto reply = ipc.dispatch(request);
    TEST_CHECK(reply);
    return reply->get<wire::PluginCatalog>();
  }

  template <typename Read> auto awaitResult(Read read) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(3);
    pollfd wake{DeferredCall::wakeFd(), POLLIN, 0};
    auto result = read();
    while (result.state == State::Loading) {
      const auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
      TEST_CHECK(remaining > 0 && poll(&wake, 1, static_cast<int>(remaining)) == 1);
      DeferredCall::drainWakeFd();
      for (auto& callback : DeferredCall::takePending()) {
        callback();
      }
      result = read();
    }
    return result;
  }

  wire::PluginCatalog complete(IpcService& ipc) {
    auto result = awaitResult([&] { return catalog(ipc); });
    TEST_CHECK(!result.catalogId.empty());
    return result;
  }

  const wire::PluginStatus& plugin(const wire::PluginCatalog& result, std::string_view id) {
    const auto it = std::ranges::find(result.plugins, id, &wire::PluginStatus::id);
    TEST_CHECK(it != result.plugins.end());
    return *it;
  }

  wire::SourceReview review(IpcService& ipc, std::string_view action, const wire::PluginSource& source) {
    json request{
        {"cmd", cmd::pluginSourcePreview},
        {wire::kSourceAction, action},
        {wire::kSourceRecord, source},
        {wire::kSourceReviewId, ""}
    };
    return awaitResult([&] {
      const auto reply = ipc.dispatch(request);
      if (!reply) {
        return wire::SourceReview{.state = State::Failed, .error = reply.error()};
      }
      auto result = reply->get<wire::SourceReview>();
      if (result.state != State::Failed) {
        TEST_CHECK(!result.reviewId.empty());
        request[wire::kSourceReviewId] = result.reviewId;
      }
      return result;
    });
  }

  IpcService::Result
  request(IpcService& ipc, const wire::PluginCatalog& snapshot, PluginAction action, const std::string& id) {
    json change = wire::PluginChange{id, snapshot.catalogId, action};
    change["cmd"] = cmd::pluginChange;
    return ipc.dispatch(change);
  }

  void publish(const fs::path& repo, std::string_view version) {
    std::string catalog;
    for (const auto* name : {"alpha", "beta"}) {
      const auto manifest = std::format(
          "id = \"test/{0}\"\nname = \"{0}\"\nversion = \"{1}\"\nplugin_api = 1\nauthor = \"test\"\ntags = []\n", name,
          version
      );
      writeFile(repo / name / "plugin.toml", manifest);
      catalog += "[[plugin]]\n" + manifest;
    }
    writeFile(repo / "catalog.toml", catalog);
    const auto git = std::format("git -C '{}' ", repo.string());
    const auto commit = git
        + "init -q && "
        + git
        + "add . && "
        + git
        + "-c user.name=Test -c user.email=test@example.invalid commit -qm "
        + std::string(version);
    TEST_CHECK(std::system(commit.c_str()) == 0);
  }

  void checkInstalled(const fs::path& root) {
    const auto repo = root / "remote";
    publish(repo, "1.0.0");
    writeFile(
        root / "config/pollen/00-plugins.toml",
        std::format(
            "[plugins]\nauto_update = \"none\"\n[[plugins.source]]\nname = \"remote\"\nkind = \"git\"\n"
            "location = \"file://{}\"\n[plugin_settings.\"test/alpha\"]\nkept = true\n",
            repo.string()
        )
    );
    ConfigService config;
    config.forceReload();
    scripting::PluginManager manager(config);
    config.addReloadCallback([&] { manager.refresh(); });
    manager.refresh();
    scripting::PluginBrowser browser(config, manager);
    IpcService ipc;
    browser.registerIpc(ipc);
    const auto source = config.config().plugins.sources.at(0);
    const auto installed = scripting::plugin_paths::gitMaterializedRoot(source);
    const auto version = [&](const char* name) {
      const auto manifest = scripting::parsePluginManifest(installed / name / "plugin.toml", nullptr);
      return manifest ? manifest->version : std::string{};
    };

    auto snapshot = complete(ipc);
    TEST_CHECK(
        request(ipc, snapshot, PluginAction::Uninstall, "test/alpha") == std::unexpected(wire::kPluginUnavailable)
    );
    for (const auto* id : {"test/alpha", "test/beta"}) {
      TEST_CHECK(request(ipc, snapshot, PluginAction::Enable, id) == true);
      snapshot = complete(ipc);
    }
    TEST_CHECK(version("alpha") == "1.0.0" && version("beta") == "1.0.0");
    TEST_CHECK(!plugin(snapshot, "test/alpha").updateAvailable);

    publish(repo, "2.0.0");
    TEST_CHECK(catalog(ipc, true).state == State::Loading);
    snapshot = complete(ipc);
    TEST_CHECK(plugin(snapshot, "test/alpha").updateAvailable);
    TEST_CHECK(plugin(snapshot, "test/alpha").availableVersion == "2.0.0" && version("alpha") == "1.0.0");
    TEST_CHECK(request(ipc, snapshot, PluginAction::Update, "test/alpha") == true);
    snapshot = complete(ipc);
    TEST_CHECK(version("alpha") == "2.0.0" && !plugin(snapshot, "test/alpha").updateAvailable);
    TEST_CHECK(version("beta") == "1.0.0" && plugin(snapshot, "test/beta").updateAvailable);

    // The next login restores missing files from the applied revision. It must keep the newer copy.
    fs::remove_all(installed / "beta");
    scripting::PluginManager next(config);
    bool restored = false;
    next.setOnChanged([&] { restored = true; });
    next.refresh();
    awaitResult([&] { return wire::PluginCatalog{.state = restored ? State::Ready : State::Loading}; });
    TEST_CHECK(version("beta") == "1.0.0" && version("alpha") == "2.0.0");

    // A busy source or an unwritable config leaves the plugin alone.
    TEST_CHECK(catalog(ipc, false).state == State::Loading);
    snapshot = complete(ipc);
    {
      std::binary_semaphore ready(0), release(0);
      std::jthread download([&] {
        const auto lock = scripting::plugin_source_locks::acquire(source.name);
        ready.release();
        release.acquire();
      });
      ready.acquire();
      TEST_CHECK(request(ipc, snapshot, PluginAction::Uninstall, "test/alpha") == std::unexpected(wire::kPluginBusy));
      release.release();
    }
    TEST_CHECK(version("alpha") == "2.0.0" && std::ranges::contains(config.config().plugins.enabled, "test/alpha"));
    TEST_CHECK(request(ipc, snapshot, PluginAction::Uninstall, "test/alpha") == true);
    snapshot = complete(ipc);
    TEST_CHECK(!plugin(snapshot, "test/alpha").enabled && !plugin(snapshot, "test/alpha").materialized);
    TEST_CHECK(!fs::exists(installed / "alpha") && version("beta") == "1.0.0");
    TEST_CHECK(config.config().plugins.enabled == std::vector<std::string>{"test/beta"});
    TEST_CHECK(config.config().plugins.pluginSettings.contains("test/alpha"));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkSources(const fs::path& root) {
    const auto settings = root / "config/pollen/00-plugins.toml";
    recorder(root / "original");
    writeFile(settings, R"(
[shell]
offline_mode = true
[plugins]
enabled = ["test/recorder", "test/other"]
[[plugins.source]]
name = "original"
kind = "path"
location = "~/original"
[[plugins.source]]
name = "inactive"
kind = "git"
location = "https://example.invalid/inactive"
enabled = false
)");
    ConfigService config;
    config.forceReload();
    scripting::PluginManager manager(config);
    config.addReloadCallback([&] { manager.refresh(); });
    manager.refresh();
    scripting::PluginBrowser browser(config, manager);
    IpcService ipc;
    browser.registerIpc(ipc);
    const auto commit = [&](const wire::SourceReview& result) {
      TEST_CHECK(result.state == State::Ready);
      return ipc.dispatch({{"cmd", cmd::pluginSourceCommit}, {wire::kSourceReviewId, result.reviewId}});
    };
    const auto& registry = scripting::PluginRegistry::instance();
    const auto original = config.config().plugins;
    const wire::PluginSource custom{"custom", wire::kSourcePath, (root / "custom").string()};
    const wire::PluginSource git{"inactive", wire::kSourceGit, "https://example.invalid/inactive", false};
    TEST_CHECK(original.sources.size() == 2 && registry.hasEntry("test/recorder:tile"));
    TEST_CHECK(!ipc.dispatch({{"cmd", cmd::pluginSourceCommit}, {wire::kSourceReviewId, ""}}));
    TEST_CHECK(!ipc.dispatch({{"cmd", cmd::pluginSourcePreview}, {wire::kSourceRecord, 7}}));
    TEST_CHECK(
        review(ipc, wire::kSourceAdd, {"inactive", wire::kSourcePath, custom.location}).error == wire::kDuplicateSource
    );
    TEST_CHECK(review(ipc, wire::kSourceAdd, {"official", wire::kSourcePath, custom.location}).state == State::Failed);
    TEST_CHECK(review(ipc, wire::kSourceAdd, {"bad", wire::kSourceGit, "--upload-pack=bad"}).state == State::Failed);
    TEST_CHECK(
        review(ipc, wire::kSourceAdd, {"remote", wire::kSourceGit, "https://example.invalid/remote"}).error
        == wire::kSourceOffline
    );
    TEST_CHECK(review(ipc, wire::kSourceAdd, custom).error == wire::kSourceUnavailable);
    recorder(root / "custom", "test/recorder", "2.0.0");
    const auto first = review(ipc, wire::kSourceAdd, custom);
    TEST_CHECK(first.ids == std::vector<std::string>{"test/recorder"});
    TEST_CHECK(first.conflicts == first.ids && first.affected == first.ids);
    TEST_CHECK(
        config.config().plugins == original && registry.findPluginDir("test/recorder") == root / "original/recorder"
    );
    config.setPluginEnabled("test/extra", true);
    TEST_CHECK(!commit(first));
    config.setPluginEnabled("test/extra", false);
    const auto addition = review(ipc, wire::kSourceAdd, custom);
    TEST_CHECK(commit(addition) == true && !commit(addition));
    config.forceReload();
    const auto& sources = config.config().plugins.sources;
    TEST_CHECK(sources.size() == 3 && sources[0] == original.sources[0] && sources[1] == original.sources[1]);
    TEST_CHECK(sources.back().name == "custom" && sources.back().enabled);
    TEST_CHECK(registry.findPluginDir("test/recorder") == root / "custom/recorder");

    // A base source which loses to another provider must not switch off that provider.
    const auto base = review(ipc, wire::kSourceRemove, {"original", wire::kSourcePath, "~/original"});
    TEST_CHECK(base.affected.empty() && commit(base) == true);
    TEST_CHECK(registry.hasEntry("test/recorder:tile"));
    const auto removal = review(ipc, wire::kSourceRemove, custom);
    TEST_CHECK(removal.affected == first.ids && commit(removal) == true);
    config.forceReload();
    TEST_CHECK(config.config().plugins.enabled == std::vector<std::string>{"test/other"});
    TEST_CHECK(fs::exists(root / "custom/recorder/plugin.toml") && fs::exists(root / "original/recorder/plugin.toml"));
    TEST_CHECK(config.config().plugins.sources == std::vector<PluginSourceConfig>{original.sources[1]});

    const auto cache = scripting::plugin_paths::sourceStorageRoot(original.sources[1]) / "sentinel";
    const auto download = scripting::plugin_paths::gitMaterializedRoot(original.sources[1]) / "sentinel";
    writeFile(cache, "cached");
    writeFile(download, "installed");
    const auto overrides = fs::path(config.configDumpJson().at("overrides_path").get<std::string>());
    TEST_CHECK(scripting::plugin_paths::pathIsInside(overrides, root));
    const auto failed = review(ipc, wire::kSourceRemove, git);
    fs::rename(overrides, root / "saved");
    fs::create_directory(overrides);
    TEST_CHECK(!commit(failed));
    TEST_CHECK(fs::exists(cache) && fs::exists(download) && config.config().plugins.sources.size() == 1);
    fs::remove(overrides);
    fs::rename(root / "saved", overrides);
    TEST_CHECK(commit(review(ipc, wire::kSourceRemove, git)) == true);
    config.forceReload();
    TEST_CHECK(config.config().plugins.sources.empty() && !fs::exists(cache) && !fs::exists(download));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
  }

  void checkBrowser(const fs::path& root) {
    const auto settings = root / "config/pollen/00-plugins.toml";
    const auto selected = root / "selected";
    recorder(root / "base", "test/recorder", "0.9.0");
    recorder(selected);
    recorder(root / "disabled", "test/hidden");
    writeFile(root / "future/catalog.toml", future);
    writeFile(settings, R"(
[plugins]
enabled = ["test/missing"]
[[plugins.source]]
name = "base"
kind = "path"
location = "~/base"
[[plugins.source]]
name = "local"
kind = "path"
location = "~/selected"
[[plugins.source]]
name = "future"
kind = "path"
location = "~/future"
[[plugins.source]]
name = "disabled"
kind = "path"
location = "~/disabled"
enabled = false
)");
    ConfigService config;
    config.forceReload();
    const auto& sources = config.config().plugins.sources;
    TEST_CHECK(sources.size() == 4 && std::ranges::all_of(sources, [](const auto& source) {
                 return source.kind == PluginSourceKind::Path;
               }));
    scripting::PluginManager manager(config);
    config.addReloadCallback([&] { manager.refresh(); });
    manager.refresh();
    scripting::PluginBrowser browser(config, manager);
    IpcService ipc;
    browser.registerIpc(ipc);
    const auto& registry = scripting::PluginRegistry::instance();
    const auto change = [&](const wire::PluginCatalog& snapshot, bool enabled,
                            const std::string& id = "test/recorder") {
      return request(ipc, snapshot, enabled ? PluginAction::Enable : PluginAction::Disable, id);
    };

    TEST_CHECK(catalog(ipc, false).state == State::Loading);
    const auto first = complete(ipc);
    TEST_CHECK(first.state == State::Ready && first.plugins.size() == 2 && first.failedSources.empty());
    const auto& row = plugin(first, "test/recorder");
    TEST_CHECK(row.source == "local" && !row.local && !row.official && !row.git);
    TEST_CHECK(row.author == "test" && row.version == "1.0.0" && row.resolvedVersion == row.version);
    TEST_CHECK(row.compatible && row.materialized && !row.enabled && !registry.hasEntry("test/recorder:tile"));
    const auto& incompatible = plugin(first, "test/future");
    TEST_CHECK(!incompatible.compatible && !incompatible.heldBack && !incompatible.materialized);
    TEST_CHECK(change(first, true, "test/future") == std::unexpected(wire::kPluginUnavailable));
    TEST_CHECK(change(first, true, "../bad") == std::unexpected(wire::kInvalidPluginChange));
    TEST_CHECK(
        ipc.dispatch({{"cmd", cmd::pluginChange}, {"id", row.id}, {"catalogId", first.catalogId}, {"action", "erase"}})
        == std::unexpected(wire::kInvalidPluginChange)
    );
    TEST_CHECK(!ipc.dispatch({{"cmd", cmd::pluginCatalog}, {wire::kRefreshCatalog, 1}}));

    fs::remove_all(root / "future");
    TEST_CHECK(catalog(ipc, true).state == State::Loading);
    const auto reviewed = complete(ipc);
    TEST_CHECK(reviewed.state == State::Ready && reviewed.plugins.size() == 1);
    TEST_CHECK(reviewed.failedSources == std::vector<std::string>{"future"});
    TEST_CHECK(change(first, true) == std::unexpected(wire::kPluginCatalogChanged));
    TEST_CHECK(change(reviewed, true) == true);
    TEST_CHECK(catalog(ipc).state == State::Loading && !registry.hasEntry("test/recorder:tile"));
    TEST_CHECK(change(reviewed, true) == std::unexpected(wire::kPluginBusy));
    const auto enabled = complete(ipc);
    TEST_CHECK(plugin(enabled, row.id).enabled && plugin(enabled, row.id).materialized);
    TEST_CHECK(registry.hasEntry("test/recorder:tile") && registry.findPluginDir(row.id) == selected / "recorder");
    // The user owns a path source, and its plugins are always current.
    TEST_CHECK(request(ipc, enabled, PluginAction::Uninstall, row.id) == std::unexpected(wire::kPluginUnavailable));
    TEST_CHECK(request(ipc, enabled, PluginAction::Update, row.id) == std::unexpected(wire::kPluginUnavailable));
    config.forceReload();
    TEST_CHECK(std::ranges::contains(config.config().plugins.enabled, row.id));
    TEST_CHECK(std::ranges::contains(config.config().plugins.enabled, "test/missing"));
    TEST_CHECK(change(enabled, false) == true);
    const auto disabled = complete(ipc);
    config.forceReload();
    TEST_CHECK(config.config().plugins.enabled == std::vector<std::string>{"test/missing"});
    TEST_CHECK(!registry.hasEntry("test/recorder:tile") && fs::exists(selected / "recorder/plugin.toml"));
    TEST_CHECK(!plugin(disabled, row.id).enabled && plugin(disabled, row.id).materialized);

    // A lower-priority copy must not become a fallback when the reviewed manifest changes.
    recorder(selected, "other/recorder");
    TEST_CHECK(change(disabled, true) == true);
    const auto failed = complete(ipc);
    TEST_CHECK(!plugin(failed, row.id).enabled && !registry.hasEntry("test/recorder:tile"));
    TEST_CHECK(config.config().plugins.enabled == std::vector<std::string>{"test/missing"});
    TEST_CHECK(change(failed, false, "test/missing") == true);
    const auto removed = complete(ipc);
    config.forceReload();
    TEST_CHECK(config.config().plugins.enabled.empty());

    const auto local = scripting::plugin_paths::localSourceRoot();
    TEST_CHECK(scripting::plugin_paths::pathIsInside(local, root));
    recorder(local);
    TEST_CHECK(change(removed, true) == true);
    const auto shadowed = complete(ipc);
    TEST_CHECK(plugin(shadowed, row.id).local && config.config().plugins.enabled.empty());
    fs::remove_all(local);
    TEST_CHECK(catalog(ipc, true).state == State::Loading);
    const auto original = complete(ipc);
    TEST_CHECK(change(original, true) == true);
    writeFile(settings, R"(
[[plugins.source]]
name = "base"
kind = "path"
location = "~/base"
)");
    config.forceReload();
    const auto changed = complete(ipc);
    TEST_CHECK(!plugin(changed, row.id).enabled && config.config().plugins.enabled.empty());
    TEST_CHECK(change(original, true) == std::unexpected(wire::kPluginCatalogChanged));
    writeFile(root / "base/catalog.toml", "# Empty catalog\n");
    TEST_CHECK(catalog(ipc, true).state == State::Loading);
    const auto empty = complete(ipc);
    TEST_CHECK(empty.state == State::Ready && empty.plugins.empty() && empty.failedSources.empty());
    fs::remove_all(root / "base");
    TEST_CHECK(catalog(ipc, true).state == State::Loading);
    const auto missing = complete(ipc);
    TEST_CHECK(missing.state == State::Failed && missing.failedSources == std::vector<std::string>{"base"});

    recorder(local);
    recorder(root / "base", "test/recorder", "0.9.0");
    writeFile(root / "config/pollen/01-offline.toml", "[shell]\noffline_mode = true\n");
    config.forceReload();
    const auto offline = complete(ipc);
    TEST_CHECK(offline.state == State::Offline && offline.plugins.size() == 1 && plugin(offline, row.id).local);
    TEST_CHECK(plugin(offline, row.id).version == "1.0.0");
  }
} // namespace

int main() {
  auto tmp = (fs::temp_directory_path() / "pollen-plugin-browser-XXXXXX").string();
  TEST_CHECK(::mkdtemp(tmp.data()));
  const fs::path root(tmp);
  ::setenv("GSETTINGS_BACKEND", "memory", 1);
  ::setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null", 1);
  ::setenv("HOME", root.c_str(), 1);
  ::setenv("XDG_RUNTIME_DIR", root.c_str(), 1);
  ::setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
  ::setenv("XDG_CONFIG_DIRS", (root / "sys").c_str(), 1);
  ::setenv("XDG_CACHE_HOME", (root / "cache").c_str(), 1);
  ::setenv("XDG_DATA_HOME", (root / "data").c_str(), 1);
  ::setenv("XDG_STATE_HOME", (root / "state").c_str(), 1);
  setApplicationIdentity(shellApplicationIdentity());
  i18n::Service::instance().init("en");
  checkRelease();
  checkSources(root);
  checkInstalled(root);
  checkBrowser(root);
  checkRecovery(root / "recovery");
  fs::remove_all(root);
}
