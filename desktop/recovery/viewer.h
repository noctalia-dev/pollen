#pragma once

#include "recovery/dialog.h"
#include "recovery/report.h"
#include "ui/controls/virtual_list_view.h"

class Label;

namespace pollen::desktop::recovery {
  class Viewer final : private VirtualListAdapter, public RecoveryPanel {
  public:
    static void run(WaylandConnection& connection, bool standalone, const bool& restart);

  private:
    enum class Action { Reading, Save, Close };
    Viewer(WaylandConnection& connection, const Reports& reports, std::size_t index, bool standalone);
    void keyboard(const KeyboardEvent& event) override;
    void close() override { m_action = Action::Close; }
    void select(std::size_t index);
    void copy();
    void status(std::string_view text, bool error = false);

    std::size_t itemCount() const override { return m_lines.size(); }
    float measureItem(Renderer& renderer, std::size_t index, float width) override;
    std::unique_ptr<Node> createItem() override;
    void bindItem(Renderer&, Node& item, std::size_t index, float width, ItemState) override;

    const Reports& m_reports;
    std::size_t m_index = 0;
    std::vector<std::string_view> m_lines;
    VirtualListView* m_list = nullptr;
    Label* m_count = nullptr;
    Label* m_status = nullptr;
    Button* m_previous = nullptr;
    Button* m_next = nullptr;
    Action m_action = Action::Reading;
  };
} // namespace pollen::desktop::recovery
