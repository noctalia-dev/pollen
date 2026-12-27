#include "theme/template_apply_service.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/community_templates_json.h"
#include "system/process/process.h"
#include "theme/gtk_extensions.h"
#include "theme/json_output.h"
#include "theme/scheme.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace pollen::desktop::theme {

  namespace {

    constexpr Logger kLog("theme_templates");

    // Request coalescing window: a burst of requests applies once, after the stream has
    // been quiet for kRequestQuietWindow, and at the latest kMaxRequestDeferral after the
    // first request of the burst.
    constexpr auto kRequestQuietWindow = std::chrono::milliseconds(100);
    constexpr auto kMaxRequestDeferral = std::chrono::milliseconds(500);

    std::string pollenThemeExecutable() { return process::resolveSiblingExecutable("pollen-theme"); }

    struct ScopedTempDir {
      std::filesystem::path path;
      ScopedTempDir() {
        std::string tmpl = (std::filesystem::temp_directory_path() / "pollen-templates-XXXXXX").string();
        if (char* created = ::mkdtemp(tmpl.data()); created != nullptr) {
          path = created;
        }
      }
      ~ScopedTempDir() {
        if (!path.empty()) {
          std::error_code ec;
          std::filesystem::remove_all(path, ec);
        }
      }
    };

    std::string schemeTypeFromConfig(const ThemeConfig& theme) {
      if (theme.wallpaperScheme.starts_with("m3-")) {
        return theme.wallpaperScheme.substr(3);
      }
      return theme.wallpaperScheme;
    }

    toml::array stringArray(const std::vector<std::string>& values) {
      toml::array out;
      for (const auto& value : values) {
        out.push_back(value);
      }
      return out;
    }

    void insertStringOrArray(toml::table& table, std::string_view key, const std::vector<std::string>& values) {
      if (values.empty()) {
        return;
      }
      if (values.size() == 1) {
        table.insert_or_assign(std::string(key), values.front());
        return;
      }
      table.insert_or_assign(std::string(key), stringArray(values));
    }

    toml::table buildUserTemplateRoot(const ThemeConfig::TemplatesConfig& templatesConfig) {
      toml::table root;

      if (!templatesConfig.customColors.empty()) {
        toml::table customColors;
        for (const auto& color : templatesConfig.customColors) {
          toml::table colorTable;
          colorTable.insert_or_assign("color", color.color);
          if (!color.color_dark.empty()) {
            colorTable.insert_or_assign("color_dark", color.color_dark);
          }
          if (!color.color_light.empty()) {
            colorTable.insert_or_assign("color_light", color.color_light);
          }
          colorTable.insert_or_assign("blend", color.blend);
          customColors.insert_or_assign(color.name, std::move(colorTable));
        }

        toml::table config;
        config.insert_or_assign("custom_colors", std::move(customColors));
        root.insert_or_assign("config", std::move(config));
      }

      toml::table userTemplates;
      for (const auto& userTemplate : templatesConfig.userTemplates) {
        if (!userTemplate.enabled) {
          continue;
        }

        toml::table templateTable;
        if (userTemplate.inputPathModes.has_value()) {
          toml::table inputPathModes;
          inputPathModes.insert_or_assign("dark", userTemplate.inputPathModes->dark);
          inputPathModes.insert_or_assign("light", userTemplate.inputPathModes->light);
          templateTable.insert_or_assign("input_path_modes", std::move(inputPathModes));
        } else if (!userTemplate.inputPath.empty()) {
          templateTable.insert_or_assign("input_path", userTemplate.inputPath);
        }
        insertStringOrArray(templateTable, "output_path", userTemplate.outputPaths);
        if (!userTemplate.outputPathDynamic.empty()) {
          templateTable.insert_or_assign("output_path_dynamic", userTemplate.outputPathDynamic);
        }
        if (!userTemplate.requiresPath.empty()) {
          templateTable.insert_or_assign("requires_path", userTemplate.requiresPath);
        }
        if (!userTemplate.compareTo.empty()) {
          templateTable.insert_or_assign("compare_to", userTemplate.compareTo);
        }
        if (!userTemplate.colorsToCompare.empty()) {
          toml::array colors;
          for (const auto& color : userTemplate.colorsToCompare) {
            toml::table colorTable;
            colorTable.insert_or_assign("name", color.name);
            colorTable.insert_or_assign("color", color.color);
            colors.push_back(std::move(colorTable));
          }
          templateTable.insert_or_assign("colors_to_compare", std::move(colors));
        }
        if (!userTemplate.preHook.empty()) {
          templateTable.insert_or_assign("pre_hook", userTemplate.preHook);
        }
        if (!userTemplate.postHook.empty()) {
          templateTable.insert_or_assign("post_hook", userTemplate.postHook);
        }
        if (!userTemplate.postAction.empty()) {
          templateTable.insert_or_assign("post_action", userTemplate.postAction);
        }
        if (userTemplate.index != 0) {
          templateTable.insert_or_assign("index", static_cast<std::int64_t>(userTemplate.index));
        }
        if (!userTemplate.hookAsync) {
          templateTable.insert_or_assign("hook_async", false);
        }
        userTemplates.insert_or_assign(userTemplate.id, std::move(templateTable));
      }

      if (!userTemplates.empty()) {
        root.insert_or_assign("templates", std::move(userTemplates));
      }
      return root;
    }

    // state.toml owner holding the template ids Pollen Desktop has applied, one key per source.
    constexpr std::string_view kStateOwner = "theme_templates";

    std::set<std::string> enabledBuiltinIds(const ThemeConfig::TemplatesConfig& templates) {
      if (!templates.enableBuiltinTemplates) {
        return {};
      }
      return {templates.builtinIds.begin(), templates.builtinIds.end()};
    }

  } // namespace

  TemplateApplyService::TemplateApplyService(
      ConfigService& config, HttpClient& http, std::chrono::milliseconds hookShutdownGrace
  )
      : m_config(config), m_community(
                              http, config,
                              [this] {
                                if (m_lastAppliedRequest) {
                                  apply(m_lastAppliedRequest->palette, m_lastAppliedRequest->defaultMode);
                                }
                              }
                          ),
        m_hookShutdownGrace(hookShutdownGrace) {
    m_worker = std::thread([this] { workerLoop(); });
  }

  TemplateApplyService::~TemplateApplyService() {
    {
      std::scoped_lock lock(m_mutex);
      m_shutdown = true;
      m_pendingRequest.reset();
    }
    m_cv.notify_one();
    std::mutex graceMutex;
    std::condition_variable graceCv;
    bool hooksDone = false;
    std::thread graceThread([this, &graceMutex, &graceCv, &hooksDone] {
      std::unique_lock lock(graceMutex);
      if (graceCv.wait_for(lock, m_hookShutdownGrace, [&hooksDone] { return hooksDone; })) {
        return;
      }
      m_hookCancel->store(true);
      kLog.warn(
          "a template hook is still running after {}s; terminating it",
          std::chrono::duration_cast<std::chrono::duration<double>>(m_hookShutdownGrace).count()
      );
    });
    if (m_worker.joinable()) {
      m_worker.join();
    }
    {
      std::scoped_lock lock(graceMutex);
      hooksDone = true;
    }
    graceCv.notify_one();
    graceThread.join();
  }

  void TemplateApplyService::setAfterApplyCallback(
      std::function<void(std::string_view appliedMode, bool paletteChanged)> callback
  ) const {
    std::scoped_lock lock(m_mutex);
    m_afterApplyCallback = std::move(callback);
  }

  void TemplateApplyService::setHeld(bool held) const {
    {
      std::scoped_lock lock(m_mutex);
      if (m_held == held) {
        return;
      }
      m_held = held;
    }
    if (!held) {
      m_cv.notify_one();
    }
  }

  void TemplateApplyService::apply(
      const GeneratedPalette& palette, std::string_view defaultMode, bool force, bool paletteChanged
  ) const {
    m_community.sync();
    ApplyRequest request = makeRequest(palette, defaultMode);
    request.force = force;
    bool queued = false;
    std::function<void()> undeliverable;
    {
      std::scoped_lock lock(m_mutex);
      m_paletteChangedOwed = m_paletteChangedOwed || paletteChanged;

      const bool busy = m_inFlight || m_pendingRequest.has_value();
      const bool retryUndo = !busy && (!m_communityIds.owed.empty() || !m_builtinIds.owed.empty());
      if (!force && !retryUndo && m_lastAppliedRequest && sameRenderPlan(request, *m_lastAppliedRequest)) {
        queued = queueRefresh(std::move(request.inputs), false);
        // The applied mode already matches, so only an owed palette change is still worth
        // reporting. It rides on the application queued or in flight; with neither, no worker
        // pass is left to carry it.
        if (m_paletteChangedOwed && !busy && !queued) {
          m_paletteChangedOwed = false;
          if (m_afterApplyCallback) {
            undeliverable = [callback = m_afterApplyCallback, mode = request.defaultMode] {
              callback(mode, /*paletteChanged=*/true);
            };
          }
        }
      } else {
        request.generation = ++m_nextGeneration;
        std::set<std::string> newBuiltins;
        request.undoBuiltinIds =
            syncAppliedIds(m_builtinIds, enabledBuiltinIds(request.templates), request.generation, newBuiltins);

        std::set<std::string> ready;
        for (const auto& manifest : request.community) {
          ready.insert(manifest.id);
          if (m_lastAppliedRequest
              && (!std::ranges::contains(m_lastAppliedRequest->community, manifest)
                  || (busy && m_lastAppliedRequest->forceCommunity.contains(manifest.id)))) {
            request.forceCommunity.insert(manifest.id);
          }
        }
        auto undoCommunityIds = syncAppliedIds(m_communityIds, ready, request.generation, request.forceCommunity);
        for (auto& id : undoCommunityIds) {
          auto path = m_community.installed(id);
          request.undoCommunity.push_back({std::move(id), std::move(path)});
        }

        // Carry forced hooks across coalescing, but a fresh bundle alone only forces its own hooks.
        const bool bundlesChanged = m_lastAppliedRequest && request.community != m_lastAppliedRequest->community;
        request.force = request.force
            || !newBuiltins.empty()
            || (m_inFlight && !bundlesChanged)
            || (m_pendingRequest && m_pendingRequest->force);
        m_lastAppliedRequest = request;
        m_pendingRequest = std::move(request);
        queued = true;
      }
    }

    if (undeliverable) {
      DeferredCall::callLater(std::move(undeliverable));
    }
    if (queued) {
      m_cv.notify_one();
    }
  }

  bool TemplateApplyService::reapplyLast() const {
    GeneratedPalette palette;
    std::string defaultMode;
    {
      std::scoped_lock lock(m_mutex);
      if (!m_lastAppliedRequest.has_value()) {
        return false;
      }
      palette = m_lastAppliedRequest->palette;
      defaultMode = m_lastAppliedRequest->defaultMode;
    }

    // A forced re-render rewrites every template, so consumers hear about it as a colour change.
    apply(palette, defaultMode, /*force=*/true, /*paletteChanged=*/true);
    return true;
  }

  void TemplateApplyService::refreshAppearance() const {
    auto inputs = TemplateInputs::capture(m_config);
    std::scoped_lock lock(m_mutex);
    if (m_lastAppliedRequest && queueRefresh(std::move(inputs), true)) {
      m_cv.notify_one();
    }
  }

  bool TemplateApplyService::queueRefresh(TemplateInputs inputs, bool checkCursor) const {
    const auto& last = m_lastAppliedRequest->inputs;
    if (inputs.appearance == last.appearance
        && inputs.iconTheme == last.iconTheme
        && !inputs.changed("config", last)
        && !(checkCursor && (m_usesCursor || m_inFlight))) {
      return false;
    }

    // Merge into any pending full pass so its forced hooks and outstanding undo work survive a burst of edits.
    m_lastAppliedRequest->inputs = std::move(inputs);
    if (m_pendingRequest) {
      m_pendingRequest->inputs = m_lastAppliedRequest->inputs;
    } else {
      m_pendingRequest = *m_lastAppliedRequest;
      m_pendingRequest->selective = true;
      m_pendingRequest->force = false;
      m_pendingRequest->forceCommunity.clear();
      m_pendingRequest->undoBuiltinIds.clear();
      m_pendingRequest->undoCommunity.clear();
    }
    m_pendingRequest->generation = ++m_nextGeneration;
    return true;
  }

  bool TemplateApplyService::sameRenderPlan(const ApplyRequest& a, const ApplyRequest& b) {
    return a.palette == b.palette
        && a.templates == b.templates
        && a.defaultMode == b.defaultMode
        && a.imagePath == b.imagePath
        && a.schemeType == b.schemeType
        && a.community == b.community;
  }

  void TemplateApplyService::registerIpc(IpcService& ipc) {
    ipc.bindRequest(pollen::desktop::ipc::cmd::communityTemplates, [this](const nlohmann::json&) -> IpcService::Result {
      return m_community.catalog();
    });
    ipc.bindRequest(
        pollen::desktop::ipc::cmd::communityTemplate, [this](const nlohmann::json& request) -> IpcService::Result {
          const auto id = request.find(pollen::desktop::ipc::community::kTemplateId);
          if (id == request.end() || !id->is_string() || !safeTemplateId(id->get_ref<const std::string&>())) {
            return std::unexpected("invalid community template id");
          }
          return m_community.review(id->get_ref<const std::string&>());
        }
    );
    ipc.bind(pollen::desktop::cli::msg::templatesApply, [this](const IpcService::Args&) -> IpcService::Result {
      if (!reapplyLast()) {
        return std::unexpected("theme palette has not been resolved yet");
      }
      return {};
    });
  }

  TemplateApplyService::ApplyRequest
  TemplateApplyService::makeRequest(const GeneratedPalette& palette, std::string_view defaultMode) const {
    const Config& config = m_config.config();
    const ThemeConfig& theme = config.theme;
    std::vector<CommunityManifest> community;
    if (theme.templates.enableCommunityTemplates) {
      for (const auto& id : theme.templates.communityIds) {
        if (std::ranges::contains(community, id, &CommunityManifest::id)) {
          continue;
        }
        if (auto path = m_community.installed(id); !path.empty()) {
          community.push_back({id, std::move(path)});
        }
      }
    }
    return ApplyRequest{
        .palette = palette,
        .templates = theme.templates,
        .inputs = TemplateInputs::capture(m_config),
        .defaultMode = std::string(defaultMode),
        .imagePath = m_config.wallpaper().palettePath(),
        .schemeType = schemeTypeFromConfig(theme),
        .community = std::move(community),
    };
  }

  void TemplateApplyService::applyRequest(ApplyRequest& request, TemplateHistory& history) const {
    const bool wantBuiltin = request.templates.enableBuiltinTemplates && !request.templates.builtinIds.empty();
    const bool wantUser = !request.templates.userTemplates.empty() || !request.templates.customColors.empty();
    const bool wantApply = wantBuiltin || wantUser || !request.community.empty();
    if (!request.selective) {
      history = {};
    }
    if ((!wantApply && request.undoBuiltinIds.empty() && request.undoCommunity.empty())
        || requestSuperseded(request.generation)) {
      return;
    }

    const bool checkCursor = request.selective && history.usesCursor();
    if (checkCursor) {
      request.inputs.resolveCursor();
    }
    TemplateHistory::Selection selected;
    if (request.selective) {
      selected = history.affected(request.inputs);
      if (selected.empty()) {
        return;
      }
    }
    // A changed conditional can start reading the cursor for the first time.
    if (!checkCursor) {
      request.inputs.resolveCursor();
    }
    ScopedTempDir tmp;
    if (tmp.path.empty()) {
      kLog.warn("failed to create temp directory for pollen-theme");
      return;
    }

    std::optional<Scheme> parsedScheme = schemeFromString(request.schemeType);
    if (!parsedScheme && !request.schemeType.empty() && !request.schemeType.starts_with("m3-")) {
      parsedScheme = schemeFromString("m3-" + request.schemeType);
    }
    const Scheme scheme = parsedScheme.value_or(Scheme::Content);
    const std::string cliScheme(schemeToString(scheme));

    const auto palettePath = tmp.path / "palette.json";
    {
      std::ofstream out(palettePath);
      out << toJson(request.palette, scheme, Variant::Both);
    }

    std::vector<std::string> args = {
        pollenThemeExecutable(),
        "--palette-json",
        palettePath.string(),
        "--scheme",
        cliScheme,
        "--default-mode",
        request.defaultMode.empty() ? "dark" : request.defaultMode,
    };
    if (!request.schemeType.empty()) {
      args.emplace_back("--scheme-type");
      args.push_back(request.schemeType);
    }
    if (!request.imagePath.empty()) {
      args.emplace_back("--image-path");
      args.push_back(request.imagePath);
    }
    if (!request.inputs.iconTheme.empty()) {
      args.emplace_back("--icon-theme");
      args.push_back(request.inputs.iconTheme);
    }
    const auto contextPath = tmp.path / "context.toml";
    args.emplace_back("--desktop-context");
    args.push_back(contextPath.string());
    if (!request.selective && !request.inputs.writeContext(contextPath)) {
      return;
    }
    if (request.inputs.config) {
      const auto configTablePath = tmp.path / "config-table.toml";
      std::ostringstream cfgBuf;
      cfgBuf << *request.inputs.config;
      std::ofstream out(configTablePath);
      out << cfgBuf.str();
      args.emplace_back("--config-table");
      args.push_back(configTablePath.string());
    }
    process::RunOptions runOptions;
    runOptions.cancel = m_hookCancel;
    runOptions.maxOutputBytes = 256U * 1024U;

    std::vector<std::string> resolvedBuiltins;
    std::vector<std::string> resolvedCommunity;
    auto undo = [&](std::string_view option, const std::string& id, const std::string& argument) {
      args.emplace_back(option);
      args.push_back(argument);
      const auto result = process::runSync(args, runOptions);
      args.pop_back();
      args.pop_back();
      if (!result || !result.err.empty()) {
        kLog.warn("{} for template '{}' exited with code {}: {}", option, id, result.exitCode, result.err);
      }
      return static_cast<bool>(result);
    };
    for (const auto& id : request.undoBuiltinIds) {
      if (requestSuperseded(request.generation)) {
        break;
      }
      if (undo("--undo-builtin", id, id)) {
        resolvedBuiltins.push_back(id);
      }
    }
    for (const auto& [id, path] : request.undoCommunity) {
      if (requestSuperseded(request.generation)) {
        break;
      }
      if (path.empty()) {
        kLog.warn("cannot undo community template '{}': installed manifest unavailable", id);
        continue;
      }
      if (undo("--undo-config", id, path.native())) {
        resolvedCommunity.push_back(id);
      }
    }
    if (!resolvedBuiltins.empty() || !resolvedCommunity.empty()) {
      DeferredCall::callLater([this, alive = std::weak_ptr(m_hookCancel), generation = request.generation,
                               builtins = std::move(resolvedBuiltins), community = std::move(resolvedCommunity)] {
        if (!alive.expired()) {
          forgetAppliedIds(m_builtinIds, builtins, generation);
          forgetAppliedIds(m_communityIds, community, generation);
        }
      });
    }
    if (!wantApply || requestSuperseded(request.generation)) {
      return;
    }

    const auto commonArgs = args.size();
    if (wantBuiltin) {
      args.emplace_back("--apply-templates");
      for (const auto& id : request.templates.builtinIds) {
        args.emplace_back("--builtin-id");
        args.push_back(id);
      }
    }
    if (wantUser) {
      const auto userTomlPath = tmp.path / "user-templates.toml";
      std::ostringstream tomlBuf;
      tomlBuf << buildUserTemplateRoot(request.templates);
      std::ofstream out(userTomlPath);
      out << tomlBuf.str();
      if (const std::string configDir = FileUtils::configDir(); !configDir.empty()) {
        args.emplace_back("--base-dir");
        args.push_back(configDir);
      }
      args.emplace_back("--config");
      args.push_back(userTomlPath.string());
    }

    runOptions.timeout = std::chrono::seconds(30);
    auto render = [&](const std::string& source, bool force) {
      if (request.selective) {
        const auto entries = selected.find(source);
        if (entries == selected.end() || !request.inputs.writeContext(contextPath, entries->second)) {
          args.resize(commonArgs);
          return;
        }
      }
      if (!force) {
        args.emplace_back("--skip-hooks-when-unchanged");
      }
      const auto result = process::runSync(args, runOptions);
      if (!result || !result.err.empty()) {
        kLog.warn("template apply for '{}' exited with code {}: {}", source, result.exitCode, result.err);
      }
      if (!result.out.empty()) {
        history.record(source, result.out);
      }
      args.resize(commonArgs);
    };
    if (wantBuiltin || wantUser) {
      render("built-in/user", request.force);
    }
    // GTK extensions load through the built-in GTK templates, so they follow the same switch.
    auto gtkTemplates = enabledBuiltinIds(request.templates);
    std::erase_if(gtkTemplates, [](const auto& id) { return !isGtkTemplate(id); });
    for (const auto& [id, path] : request.community) {
      if (requestSuperseded(request.generation)) {
        return;
      }
      for (const auto& gtk : gtkTemplates) {
        args.emplace_back("--gtk-extension");
        args.push_back(gtk);
      }
      args.emplace_back("--config");
      args.push_back(path.native());
      render(id, request.force || request.forceCommunity.contains(id));
    }
    if (request.selective || gtkTemplates.empty() || requestSuperseded(request.generation)) {
      return;
    }
    std::vector<toml::table> manifests;
    for (const auto& manifest : request.community) {
      try {
        manifests.push_back(toml::parse_file(manifest.path.native()));
      } catch (const toml::parse_error& err) {
        kLog.warn("cannot read community template '{}': {}", manifest.id, err.what());
      }
    }
    for (const auto& gtk : gtkTemplates) {
      std::vector<std::filesystem::path> files;
      for (const auto& manifest : manifests) {
        std::ranges::copy(gtkExtensionFiles(manifest, gtk), std::back_inserter(files));
      }
      if (!syncGtkExtensions(gtk, files)) {
        kLog.warn("cannot update the {} extensions", gtk);
      }
    }
  }

  std::vector<std::string> TemplateApplyService::syncAppliedIds(
      AppliedTemplateIds& ids, const std::set<std::string>& enabled, std::uint64_t generation,
      std::set<std::string>& newlyEnabled
  ) const {
    if (!ids.loaded) {
      if (const auto encoded = m_config.stateString(kStateOwner, ids.stateKey)) {
        for (std::string& id : StringUtils::splitWhitespace(*encoded)) {
          // Older state files tracked selections even when no bundle had ever been installed.
          if (&ids == &m_communityIds
              && (!safeTemplateId(id) || (!enabled.contains(id) && m_community.installed(id).empty()))) {
            continue;
          }
          ids.applied.emplace(std::move(id));
        }
      }
      ids.loaded = true;
    }

    // An id still owed an undo counts as new: its undo hook may already have run.
    for (const auto& id : enabled) {
      if (!ids.applied.contains(id) || ids.owed.contains(id)) {
        newlyEnabled.insert(id);
      }
    }

    // Everything applied or still owing an undo, minus what is enabled again now. Owed ids
    // survive a request that never ran (coalesced away, superseded) and a restart.
    std::map<std::string, std::uint64_t> owed;
    for (const auto& [id, since] : ids.owed) {
      if (!enabled.contains(id)) {
        owed.emplace(id, since);
      }
    }
    for (const auto& id : ids.applied) {
      if (!enabled.contains(id)) {
        owed.try_emplace(id, generation);
      }
    }
    ids.owed = std::move(owed);

    ids.applied = enabled;
    std::vector<std::string> owedIds;
    owedIds.reserve(ids.owed.size());
    for (const auto& id : ids.owed | std::views::keys) {
      ids.applied.insert(id);
      owedIds.push_back(id);
    }
    persistAppliedIds(ids);

    return owedIds;
  }

  void TemplateApplyService::forgetAppliedIds(
      AppliedTemplateIds& ids, const std::vector<std::string>& resolved, std::uint64_t generation
  ) const {
    if (resolved.empty()) {
      return;
    }
    for (const auto& id : resolved) {
      // An id re-enabled since this undo is no longer owed; one disabled again later owes a new undo.
      const auto it = ids.owed.find(id);
      if (it != ids.owed.end() && it->second <= generation) {
        ids.owed.erase(it);
        ids.applied.erase(id);
      }
    }
    persistAppliedIds(ids);
  }

  void TemplateApplyService::persistAppliedIds(const AppliedTemplateIds& ids) const {
    m_config.setStateString(
        kStateOwner, ids.stateKey, StringUtils::join({ids.applied.begin(), ids.applied.end()}, " ")
    );
  }

  void TemplateApplyService::workerLoop() {
    TemplateHistory history;
    while (true) {
      ApplyRequest request;
      {
        std::unique_lock lock(m_mutex);

        // Wait for initial request
        m_cv.wait(lock, [this] { return m_shutdown || m_pendingRequest.has_value(); });

        if (m_shutdown) {
          return;
        }

        // Coalesce bursts of requests (theme scrubbing, wallpaper cycling) into one
        // application: wait for a quiet window, but never defer past kMaxRequestDeferral
        // from the first request of the burst, so a steady request stream still applies.
        const auto burstStart = std::chrono::steady_clock::now();
        const auto deferralLimit = burstStart + kMaxRequestDeferral;
        auto quietUntil = burstStart + kRequestQuietWindow;
        auto lastGeneration = m_nextGeneration;

        while (!m_shutdown) {
          const auto wakeAt = std::min(quietUntil, deferralLimit);
          if (std::chrono::steady_clock::now() >= wakeAt) {
            break;
          }
          m_cv.wait_until(lock, wakeAt);
          if (m_nextGeneration != lastGeneration) {
            lastGeneration = m_nextGeneration;
            quietUntil = std::chrono::steady_clock::now() + kRequestQuietWindow;
          }
        }

        // A held service applies nothing until released; the newest request is kept.
        m_cv.wait(lock, [this] { return m_shutdown || !m_held; });

        if (m_shutdown) {
          return;
        }

        request = std::move(*m_pendingRequest);
        m_pendingRequest.reset();
        m_inFlight = true;
      }

      applyRequest(request, history);
      history.previous = std::move(request.inputs);
      const bool usesCursor = history.usesCursor();

      std::function<void()> afterApplyCallback;
      {
        std::scoped_lock lock(m_mutex);
        m_inFlight = false;
        m_usesCursor = usesCursor;
        // A superseded generation reports nothing and leaves an owed palette change to the
        // generation that replaced it.
        if (!m_shutdown && request.generation == m_nextGeneration) {
          if (m_afterApplyCallback && (!request.selective || m_paletteChangedOwed)) {
            const bool paletteChanged = std::exchange(m_paletteChangedOwed, false);
            afterApplyCallback = [callback = m_afterApplyCallback, mode = request.defaultMode, paletteChanged] {
              callback(mode, paletteChanged);
            };
          }
        }
      }
      if (afterApplyCallback) {
        DeferredCall::callLater(std::move(afterApplyCallback));
      }
    }
  }

  bool TemplateApplyService::requestSuperseded(std::uint64_t generation) const {
    std::scoped_lock lock(m_mutex);
    // A selective refresh needs the completed render's read set, including entries still waiting to run.
    return m_shutdown || (generation != m_nextGeneration && (!m_pendingRequest || !m_pendingRequest->selective));
  }

} // namespace pollen::desktop::theme
