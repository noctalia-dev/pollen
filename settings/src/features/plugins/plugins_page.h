#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/community_plugins.h"

#include <optional>
#include <string>
#include <vector>

class Flex;

namespace pollen {
  struct Dialog;

  class PluginsPage {
  public:
    explicit PluginsPage(PageHost page);
    void setVisible(bool visible);
    void build(Flex& content);

  private:
    using Change = desktop::ipc::community::PluginChange;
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
    void addCard(Flex& band, const Row& row, float width);
    Dialog review(std::string id);
    bool busy() const { return m_job.pending() || m_poll.active(); }

    PageHost m_page;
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
  };
} // namespace pollen
