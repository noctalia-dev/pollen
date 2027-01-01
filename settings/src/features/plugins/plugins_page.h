#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/community_plugins.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Flex;

namespace pollen {
  class SettingControls;
  struct Dialog;
  struct Setting;

  class PluginsPage {
  public:
    PluginsPage(PageHost page, SettingControls& controls);
    void setVisible(bool visible);
    void build(Flex& content);
    void setSourcesVisible(bool visible);
    void buildSources(Flex& content);
    // Does nothing for a plugin that is off or has no settings of its own.
    void openSettings(const std::string& id, std::function<void()> back = {});
    bool editing() const { return m_fields != nullptr; }

  private:
    using Change = desktop::ipc::community::PluginChange;
    using Action = desktop::ipc::community::PluginAction;
    using Catalog = desktop::ipc::community::PluginCatalog;
    struct Row {
      std::size_t index;
      bool unavailable;
      std::string source, sortName, search;
    };

    void load(std::optional<bool> refresh);
    void apply(const Change& change);
    void indexCatalog();
    void toolbar(Flex& content, bool wide);
    void addCard(Flex& band, const Row& entry, float width);
    void openReview(const std::string& id, const std::string& catalogId);
    Dialog review(std::string id);
    void confirmUninstall(const std::string& id, const std::string& name);
    void fillSettings(Flex& body, const std::string& id);
    bool busy() const { return m_job.pending() || m_poll.active(); }

    struct SourceDraft;
    bool canEditSources() const;
    void loadSourceStatus(std::optional<bool> refresh);
    void openSource(std::optional<desktop::ipc::community::PluginSource> source);
    void fillSourceDialog(const std::shared_ptr<SourceDraft>& draft, Flex& body, Flex& footer);
    void checkSource(const std::shared_ptr<SourceDraft>& draft);
    void commitSource(const std::shared_ptr<SourceDraft>& draft);

    PageHost m_page;
    SettingControls& m_controls;
    std::shared_ptr<const std::vector<Setting>> m_fields; // Set while plugin settings are open.
    bool m_visible = false, m_reload = false;
    bool m_installed = false;
    std::string m_query;
    std::size_t m_sourceRevision = 0;
    bool m_offline = false, m_writable = false;
    std::vector<std::string> m_enabled;
    std::optional<Catalog> m_catalog;
    std::vector<Row> m_rows;
    std::optional<Change> m_pending;
    Timer m_poll;
    ServiceJob m_job;

    struct SourceStatus {
      std::size_t revision;
      bool offline;
      std::string error;
      Timer poll;
      ServiceJob job;
    };
    std::optional<SourceStatus> m_sourceStatus;
    ServiceJob m_sourcePreview, m_sourceCommit;
  };
} // namespace pollen
