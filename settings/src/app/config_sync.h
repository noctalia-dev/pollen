#pragma once

#include "backends/desktop/store.h"
#include "backends/umbriel/store.h"
#include "model/model.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/recording.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace pollen {
  class Navigation;

  struct ConfigSyncHost {
    Model& model;
    const Navigation& navigation;
    // False while new values would disturb an edit in progress.
    std::function<bool()> canRefresh;
    // A snapshot is ready for applyRefresh().
    std::function<void()> refreshReady;
    std::function<void()> paletteChanged;
    // The user changed a setting, which commit() is about to save.
    std::function<void()> edited;
    std::function<void()> desktopSaved;
    std::function<void()> failed;
    std::function<void()> rebuild;
    std::function<void(std::uint16_t effects)> applyEffects;
  };

  // Moves settings between the model and the two programs that store them.
  class ConfigSync {
  public:
    enum class Backend { Desktop, Umbriel };

    // A backend problem shown at the top of every view.
    struct Problem {
      std::string message;           // Plain text; `backticked` runs show as inline code.
      std::function<void()> retry;   // Shows a Retry button when set.
      std::function<void()> discard; // Shows a Discard button when set.
    };

    explicit ConfigSync(ConfigSyncHost host);

    umbriel::Store& umbriel() { return m_umbriel; }
    const umbriel::Store& umbriel() const { return m_umbriel; }
    const desktop::Store& desktop() const { return m_desktop; }
    const desktop::ipc::RecordingInputs& recordingInputs() const { return m_recordingInputs; }
    const desktop::ipc::gtk::Catalog& gtkThemes() const { return m_gtkThemes; }
    const desktop::ipc::qt::Catalog& qtColorSchemes() const { return m_qtColorSchemes; }
    bool canEditDesktop() const { return !m_desktopFailure && m_desktop.writable(); }
    bool desktopFailed() const { return m_desktopFailure.has_value(); }
    bool umbrielFailed() const { return m_umbrielFailure.has_value(); }
    std::vector<Problem> problems();

    // Loads both backends and starts listening for changes.
    void start();
    bool save(Backend backend) { return sync(backend, Operation::Save); }
    // Saves an edited setting and applies its effects.
    void commit(const Setting& field);
    // Saves everything `current` has pending. False when a backend failed.
    bool commitPage(const Page& current);
    bool canReset(const Page& page) const;

    // Reads both backends again in the background.
    void refresh() { refresh(false); }
    void desktopChanged();
    // Umbriel's configuration is about to change, so a snapshot being read is out of date.
    void umbrielChanged();
    void applyRefresh();

    int eventFd() const { return m_events.fd(); }
    void processEvents();
    void reconnect();

  private:
    enum class Operation { Load, Save };
    struct Refresh {
      bool staleUmbriel = false, staleDesktop = false;
      std::optional<umbriel::Store::Snapshot> umbriel;
      std::optional<desktop::Store::Snapshot> desktop;
      std::optional<desktop::ipc::RecordingInputs> inputs;
      std::optional<desktop::ipc::gtk::Catalog> gtkThemes;
      std::optional<desktop::ipc::qt::Catalog> qtColorSchemes;
      std::vector<Model::AppTemplate> templates;
      bool empty() const {
        return !umbriel && !desktop && !inputs && !gtkThemes && !qtColorSchemes && templates.empty();
      }
    };

    bool sync(Backend backend, Operation operation);
    void refresh(bool desktopOnly);

    ServiceJob m_loginPointer;
    ServiceJob m_loginOutput;
    ConfigSyncHost m_host;
    umbriel::Store m_umbriel;
    desktop::Store m_desktop;
    std::optional<Operation> m_desktopFailure, m_umbrielFailure;
    bool m_umbrielOutdated = false; // The running Umbriel lacks the commands that describe its settings.
    desktop::ipc::Subscription m_events;
    desktop::ipc::RecordingInputs m_recordingInputs;
    desktop::ipc::gtk::Catalog m_gtkThemes;
    desktop::ipc::qt::Catalog m_qtColorSchemes;
    bool m_desktopDirty = false;
    std::shared_ptr<Refresh> m_refresh;
    std::jthread m_worker; // Reads the stores, so it has to stop before they go away.
  };
} // namespace pollen
