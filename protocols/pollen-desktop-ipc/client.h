#pragma once

#include "audio.h"
#include "bluetooth.h"
#include "community_palettes.h"
#include "community_plugins.h"
#include "community_templates.h"
#include "gtk.h"
#include "lock_appearance.h"
#include "network.h"
#include "qt.h"

#include <chrono>
#include <expected>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  std::string socketPath();

  class Subscription {
  public:
    Subscription() = default;
    ~Subscription();
    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;

    void start(std::string_view path);
    int fd() const { return m_fd; }
    bool connected() const { return m_ready; }
    // Drain available frames, coalescing changes since the last poll.
    struct Changes {
      bool config = false;
      nlohmann::json palette;
    };
    Changes drain();

  private:
    void reset();
    int m_fd = -1;
    bool m_ready = false;
    std::string m_buffer;
  };

  using Reply = std::expected<nlohmann::json, std::string>;
  using Deadline = std::chrono::steady_clock::time_point;

  // PipeWire node name to display label. Numeric node IDs change on reconnect.
  using RecordingInputs = std::map<std::string, std::string>;
  std::expected<RecordingInputs, std::string> recordingInputs(std::string_view socket, Deadline deadline);
  // Sender identifiers and display names only. Message contents stay in Desktop.
  using NotificationSenders = std::map<std::string, std::string>;
  std::expected<NotificationSenders, std::string> notificationSenders(std::string_view socket, Deadline deadline);
  std::expected<audio::Status, std::string> audioStatus(std::string_view socket, Deadline deadline);
  Reply audioAction(std::string_view socket, const audio::Action& action, Deadline deadline);
  std::expected<bluetooth::Status, std::string> bluetoothStatus(std::string_view socket, Deadline deadline);
  Reply bluetoothAction(std::string_view socket, const bluetooth::Request& action, Deadline deadline);
  std::expected<network::Status, std::string> networkStatus(std::string_view socket, Deadline deadline);
  Reply networkSave(std::string_view socket, const network::Edit& edit, Deadline deadline);
  Reply defaultTerminal(std::string_view socket, Deadline deadline, std::optional<std::string_view> id = {});
  Reply identifyDisplays(std::string_view socket, std::span<const std::string> connectors, Deadline deadline);
  Reply calendarAccounts(std::string_view socket, Deadline deadline);
  Reply calendarSave(std::string_view socket, nlohmann::json request, Deadline deadline);
  Reply calendarRemove(std::string_view socket, std::string_view id, std::string_view revision, Deadline deadline);
  Reply calendarRefresh(std::string_view socket, Deadline deadline);
  Reply configDump(std::string_view socket, Deadline deadline);
  Reply configOverrides(
      std::string_view socket, const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll, Deadline deadline
  );
  Reply configReload(std::string_view socket, Deadline deadline);
  // The resolved desktop icon theme. Empty uses the toolkit fallback themes.
  Reply iconTheme(std::string_view socket, Deadline deadline);
  // The first request starts loading the catalog. Ask again while its state is Loading.
  std::expected<community::Catalog, std::string> communityPalettes(std::string_view socket, Deadline deadline);
  // The palettes in the user's palette directory. Always ready.
  std::expected<community::Catalog, std::string> customPalettes(std::string_view socket, Deadline deadline);
  std::expected<community::TemplateCatalog, std::string>
  communityTemplates(std::string_view socket, Deadline deadline, bool refresh = false);
  std::expected<community::TemplateReview, std::string>
  communityTemplate(std::string_view socket, std::string_view id, Deadline deadline);
  // Send false on open, true for an explicit refresh, and omit while polling.
  std::expected<community::PluginCatalog, std::string>
  pluginCatalog(std::string_view socket, Deadline deadline, std::optional<bool> refresh = {});
  Reply pluginChange(std::string_view socket, const community::PluginChange& change, Deadline deadline);
  // An empty reviewId starts a check. Only the resulting reviewId can commit it.
  std::expected<community::SourceReview, std::string> pluginSourcePreview(
      std::string_view socket, std::string_view action, const community::PluginSource& source,
      std::string_view reviewId, Deadline deadline
  );
  Reply pluginSourceCommit(std::string_view socket, std::string_view reviewId, Deadline deadline);
  Reply syncPointer(std::string_view socket, gtk::PointerChanges changes, Deadline deadline);
  std::expected<gtk::Catalog, std::string> gtkThemes(std::string_view socket, Deadline deadline);
  std::expected<qt::Catalog, std::string> qtColorSchemes(std::string_view socket, Deadline deadline);
  Reply palettes(std::string_view socket, Deadline deadline);
  Reply templates(std::string_view socket, Deadline deadline);
  Reply themePalette(std::string_view socket, Deadline deadline);
  struct LockAppearance {
    // Missing connectors use defaultPath. An explicit empty path disables that output's wallpaper.
    std::map<std::string, std::string> wallpapers;
    std::string defaultPath;
    std::string timeFormat;
    std::string dateFormat;
    std::string passwordStyle;
    appearance::Panel panel;
    float cornerRadiusScale = 1.0F;
  };
  std::expected<LockAppearance, std::string> lockAppearance(std::string_view socket, Deadline deadline);
  Reply command(
      std::string_view socket, std::string_view name, std::span<const std::string_view> args, std::string_view cwd,
      Deadline deadline
  );
} // namespace pollen::desktop::ipc
