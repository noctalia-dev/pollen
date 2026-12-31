#pragma once

#include "model/model.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop {
  using Result = SettingsState::SaveResult;
  using Json = nlohmann::json;

  // The app templates the desktop ships. Empty when it did not answer.
  std::vector<Model::AppTemplate> builtinTemplates(const std::string& socket);

  class Store {
  public:
    struct Snapshot {
      std::string path;
      std::string wallpaper; // A file, or "color:#rrggbb". The one chosen last when displays differ.
      std::string systemIconTheme;
      text::FontFamilies systemFonts;
      Json base, overrides, effective, palette, magnifiedDocks, widgetTypes, pluginTypes, homeControls;
      Json widgetActions, barBaseline, schema;
      bool operator==(const Snapshot&) const = default;
    };
    using ReadResult = std::expected<Snapshot, std::string>;

    explicit Store(std::string socket = {});
    [[nodiscard]] ReadResult read() const;
    [[nodiscard]] std::expected<bool, std::string> refresh(Model& model, Snapshot snapshot);
    [[nodiscard]] Result load(Model& model);
    [[nodiscard]] Result save(Model& model);
    bool writable() const { return !m_snapshot.path.empty(); }
    // A source can change location without changing its name in the model.
    std::size_t pluginSourceRevision() const { return m_pluginSourceRevision; }
    const Json& pluginSources() const;
    const Json& palette() const { return m_snapshot.palette; }
    const std::string& wallpaper() const { return m_snapshot.wallpaper; }
    const std::string& systemIconTheme() const { return m_snapshot.systemIconTheme; }
    std::string iconTheme(const Model& model) const;
    void setPalette(Json colors) { m_snapshot.palette = std::move(colors); }

  private:
    void apply(Model& model, Snapshot snapshot);
    std::string m_socket;
    Snapshot m_snapshot;
    std::size_t m_pluginSourceRevision = 0;
  };
} // namespace pollen::desktop
