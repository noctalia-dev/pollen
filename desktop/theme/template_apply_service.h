#pragma once

#include "config/config_types.h"
#include "config/toml.h" // IWYU pragma: keep
#include "theme/community_template_service.h"
#include "theme/palette.h"
#include "theme/template_inputs.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

class ConfigService;
class HttpClient;
class IpcService;

namespace pollen::desktop::theme {

  class TemplateApplyService {
  public:
    // How long teardown lets running template hooks finish before terminating them.
    static constexpr std::chrono::milliseconds kDefaultHookShutdownGrace{5000};

    explicit TemplateApplyService(
        ConfigService& config, HttpClient& http, std::chrono::milliseconds hookShutdownGrace = kDefaultHookShutdownGrace
    );
    ~TemplateApplyService();

    TemplateApplyService(const TemplateApplyService&) = delete;
    TemplateApplyService& operator=(const TemplateApplyService&) = delete;

    // Full applications notify with the applied mode. Input-only refreshes do not fire color hooks. `paletteChanged`
    // marks this apply as one whose palette differs from the last; the flag is owed until a
    // non-superseded application reports it, so a later apply() that coalesces with,
    // supersedes, or deduplicates against this one still passes it on.
    void apply(
        const GeneratedPalette& palette, std::string_view defaultMode, bool force = false, bool paletteChanged = false
    ) const;
    // Check inherited preferences even when no palette or desktop config changed.
    void refreshAppearance() const;
    // The notification handler. Sticky: set once.
    void setAfterApplyCallback(std::function<void(std::string_view appliedMode, bool paletteChanged)> callback) const;
    // While held, no new application starts: requests keep coalescing into the pending one,
    // which starts once the hold is released. An application already running is not paused.
    void setHeld(bool held) const;
    void registerIpc(IpcService& ipc);

  private:
    // Template ids of one source (built-in or community) whose output Pollen Desktop has put on
    // disk: the enabled ones plus the ones still owing an undo. Mirrors one key of
    // [theme_templates] in state.toml, so a disable survives a restart between queueing the
    // request and running its undo hook. Main thread only.
    struct AppliedTemplateIds {
      std::string_view stateKey;
      std::set<std::string> applied;
      // Owed id -> generation that disabled it, so a late undo completion cannot settle a
      // newer disable of the same id.
      std::map<std::string, std::uint64_t> owed;
      bool loaded = false;
    };

    struct CommunityManifest {
      std::string id;
      std::filesystem::path path;
      bool operator==(const CommunityManifest&) const = default;
    };

    struct ApplyRequest {
      GeneratedPalette palette;
      ThemeConfig::TemplatesConfig templates;
      TemplateInputs inputs;
      bool selective = false;
      std::string defaultMode;
      std::string imagePath;
      std::string schemeType;
      // Immutable generation paths keep downloads from changing a queued or running application.
      std::vector<CommunityManifest> community;
      std::set<std::string> forceCommunity;
      // Templates Pollen Desktop has applied and that are no longer enabled: their undo hooks
      // run before this request's templates.
      std::vector<std::string> undoBuiltinIds;
      std::vector<CommunityManifest> undoCommunity;
      std::uint64_t generation = 0;
      // Forced requests run hooks even for entries whose outputs did not change.
      bool force = false;
    };

    bool reapplyLast() const;
    ApplyRequest makeRequest(const GeneratedPalette& palette, std::string_view defaultMode) const;
    bool queueRefresh(TemplateInputs inputs, bool checkCursor) const;
    static bool sameRenderPlan(const ApplyRequest& a, const ApplyRequest& b);
    // Diffs `enabled` against the ids Pollen Desktop has applied and returns the ids that still
    // owe an undo; ids newly owed are stamped with `generation`. Reports ids not applied before or still owed.
    [[nodiscard]] std::vector<std::string> syncAppliedIds(
        AppliedTemplateIds& ids, const std::set<std::string>& enabled, std::uint64_t generation,
        std::set<std::string>& newlyEnabled
    ) const;
    // Clears ids whose undo hook ran in `generation` from the applied/owed sets, unless a
    // later generation disabled them again.
    void
    forgetAppliedIds(AppliedTemplateIds& ids, const std::vector<std::string>& resolved, std::uint64_t generation) const;
    void persistAppliedIds(const AppliedTemplateIds& ids) const;
    void applyRequest(ApplyRequest& request, TemplateHistory& history) const;
    void workerLoop();
    bool requestSuperseded(std::uint64_t generation) const;

    ConfigService& m_config;
    mutable CommunityTemplateService m_community;
    mutable std::mutex m_mutex;
    mutable std::condition_variable m_cv;
    mutable std::optional<ApplyRequest> m_pendingRequest;
    mutable std::optional<ApplyRequest> m_lastAppliedRequest;
    mutable AppliedTemplateIds m_builtinIds{.stateKey = "applied_builtin_ids"};
    mutable AppliedTemplateIds m_communityIds{.stateKey = "applied_community_ids"};
    mutable std::thread m_worker;
    mutable std::uint64_t m_nextGeneration = 0;
    mutable bool m_shutdown = false;
    mutable bool m_inFlight = false;
    bool m_usesCursor = false;
    mutable bool m_held = false;
    mutable std::function<void(std::string_view appliedMode, bool paletteChanged)> m_afterApplyCallback;
    // A palette change has been reported to apply() and not yet passed on to the handler.
    mutable bool m_paletteChangedOwed = false;
    // Raised once the shutdown grace elapses to terminate the running helper's process group.
    std::shared_ptr<std::atomic<bool>> m_hookCancel = std::make_shared<std::atomic<bool>>(false);
    std::chrono::milliseconds m_hookShutdownGrace;
  };

} // namespace pollen::desktop::theme
