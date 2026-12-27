#pragma once

#include "app/page_host.h"
#include "catalog/catalog.h"
#include "dialogs/dialog.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/community_palettes.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class Node;

namespace pollen {
  // Chooses a community or custom palette, and stays open to try several. Palettes of one family share a row that opens
  // the family.
  class PalettePicker {
  public:
    using Choose = std::function<void(const std::string& name)>;

    explicit PalettePicker(PageHost page) : m_page(std::move(page)) {}

    // A button that shows the chosen palette and opens the picker.
    std::unique_ptr<Node> field(const Setting& setting, const std::string& current, bool active, Choose choose);

  private:
    using Palette = desktop::ipc::community::Palette;

    void open(bool custom, std::string current, Choose choose);
    void openFamily(std::string family);
    void load();
    Dialog describe();
    std::string emptyMessage() const;
    std::vector<const Palette*> matches(std::string_view search) const;
    std::size_t fill(Flex& list, std::string_view query);
    std::unique_ptr<Node> item(const Palette& palette);
    std::unique_ptr<Node> familyItem(const Palette& first, std::size_t count);
    std::unique_ptr<Node> preview(const Palette& palette) const;
    // Focuses the control keyed `focus` afterwards, or the search field when it is empty.
    void pick(const std::string& name, std::string focus = {});

    PageHost m_page;
    desktop::ipc::community::Catalog m_catalog;
    bool m_custom = false; // Lists the palettes in the user's directory instead of the community ones.
    std::string m_current;
    std::string m_family; // The open family, empty for the whole catalog.
    float m_catalogScroll = 0;
    Choose m_choose;
    bool m_open = false;
    ServiceJob m_job;
  };
} // namespace pollen
