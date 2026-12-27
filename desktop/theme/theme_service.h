#pragma once

#include "config/config_types.h"
#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "theme/community_palette_service.h"
#include "theme/palette.h"
#include "theme/scheme.h"
#include "ui/palette.h"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

class ConfigService;
class HttpClient;
class IpcService;

namespace pollen::desktop::theme {

  class ThemeService {
  public:
    using ChangeCallback = std::function<void()>;
    // Carries the resolved [theme].mode: the app-facing mode templates and the GTK color
    // scheme run in. Shell-facing consumers read resolvedShellMode()/isLightMode().
    using ResolvedCallback = std::function<void(const GeneratedPalette&, std::string_view)>;

    ThemeService(ConfigService& config, HttpClient& http);
    ~ThemeService();

    ThemeService(const ThemeService&) = delete;
    ThemeService& operator=(const ThemeService&) = delete;

    // Snaps the palette to the resolved theme (no fade). Used at startup.
    void apply();
    static void renderLoginTemplate(const ConfigService& config, const char* id);

    // Resolves the target theme and cross-fades to it.
    void onConfigReload();
    void onWallpaperChange();
    void onAutoSchemeChanged();
    void setAutoCoordinates(std::optional<double> latitude, std::optional<double> longitude);
    void toggleLightDark();
    void cycleMode();
    ThemeMode configuredMode() const noexcept;
    // Pollen Desktop's own resolved mode ([theme].shell_mode, or [theme].mode when it follows).
    bool isLightMode() const noexcept;
    std::map<std::string, std::string> resolvedColors() const;
    std::string_view resolvedShellMode() const noexcept;
    // The resolved [theme].mode, which drives apps.
    std::string_view resolvedMode() const noexcept;
    // True while the palette cross-fades; the live palette is not the resolved theme yet.
    bool transitioning() const noexcept { return m_transitionAnimId != 0; }

    void setChangeCallback(ChangeCallback callback);
    void setResolvedCallback(ResolvedCallback callback);

    // Runs when a community catalog or the scheme previews finish loading.
    void setPalettesLoadedCallback(std::function<void()> callback);
    // Starts loading when there is no recent catalog.
    const ipc::community::Catalog& communityCatalog();
    // The colors each wallpaper scheme gives the current wallpaper, named by scheme. Empty while loading.
    const std::vector<ipc::community::Palette>& schemePreviews();

    void registerIpc(IpcService& ipc);

    // Writes the current wallpaper-generated palette to ~/.config/pollen/palettes/
    // and switches palette source to custom.
    [[nodiscard]] bool saveWallpaperPaletteAsCustom(std::string* paletteNameOut, std::string* errorOut = nullptr);

  private:
    // Both modes come back together, so changing mode never needs another process.
    struct PaletteKey {
      PaletteSource source = PaletteSource::Builtin;
      std::string name = "Pollen";
      Scheme scheme = Scheme::Content;
      std::filesystem::file_time_type modified;
      bool standardTerminal = false;
      bool pureBlack = false;
      bool highContrast = false;

      bool operator==(const PaletteKey&) const = default;
    };

    static PaletteKey paletteKey(
        const ConfigService& config, std::string_view communityDownload = {}, const PaletteKey* cached = nullptr
    );
    static std::vector<std::string> paletteCommand(const PaletteKey& key);
    // Downloads the chosen community palette once per run. The stored copy stays in use until then.
    void updateCommunityPalette();
    static std::optional<GeneratedPalette> generatePalette(const PaletteKey& key);
    void resolveAndSet(bool animate);
    void requestPalette(const PaletteKey& key);
    void paletteWorkerLoop();
    void queueResolvedCallback(const GeneratedPalette& generated, std::string_view mode);
    void flushResolvedCallback(bool defer);
    void startTransition(const Palette& target);
    void finishTransition(bool deferResolvedCallback);
    void tickTransition();
    void rescheduleAutoTimer();
    bool hasAutoMode() const noexcept;

    ConfigService& m_config;
    CommunityPaletteService m_communityPalettes;
    std::function<void()> m_palettesLoaded;
    std::string m_previewedWallpaper;
    std::vector<ipc::community::Palette> m_schemePreviews;
    std::string m_communityDownload; // Being downloaded.
    std::string m_communityUpdated;  // Downloaded last.
    std::optional<GeneratedPalette> m_cachedPalette;
    PaletteKey m_cachedKey;
    std::optional<PaletteKey> m_requested;
    std::optional<PaletteKey> m_failed;
    std::mutex m_workerMutex;
    std::condition_variable m_workerCv;
    std::optional<PaletteKey> m_queued;
    bool m_shutdown = false;
    std::thread m_worker;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

    ChangeCallback m_changeCallback;
    ResolvedCallback m_resolvedCallback;
    // External template/hooks callbacks are delayed until the shell palette is
    // applied, and deferred callbacks must be able to drop stale resolves.
    std::optional<GeneratedPalette> m_pendingResolvedPalette;
    std::string m_pendingResolvedMode;
    std::uint64_t m_resolvedCallbackGeneration = 0;

    AnimationManager m_animations;
    Timer m_transitionTimer;
    Palette m_fromPalette{};
    Palette m_targetPalette{};
    AnimationManager::Id m_transitionAnimId = 0;
    bool m_transitionResolvedCallbackFlushed = false;
    bool m_isShellLightMode = false;
    bool m_isLightMode = false;
    std::optional<double> m_autoLatitude;
    std::optional<double> m_autoLongitude;
    Timer m_autoTimer;
  };

} // namespace pollen::desktop::theme
