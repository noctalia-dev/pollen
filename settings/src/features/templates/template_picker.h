#pragma once

#include "app/page_host.h"
#include "dialogs/dialog.h"
#include "model/model.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/community_templates.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pollen {
  class TemplatePicker {
  public:
    explicit TemplatePicker(PageHost page) : m_page(std::move(page)) {}

    const char* styleNotice(const Setting& field) const;
    void addBuiltinControls(Flex& block, const Setting& field, const std::function<void(StringList)>& change);
    void addControls(Flex& block, const Setting& field);

  private:
    struct Option {
      std::string id, label, category, search;
    };

    void loadCatalog(bool refresh = false);
    Dialog catalogDialog();
    auto matches(std::string_view query) const;
    void review(std::string id);
    Dialog reviewDialog();
    void fillReview(Flex& body);
    void apply(const std::string& id, bool selected);
    void openFile(std::string_view file);

    PageHost m_page;
    const Setting* m_field = nullptr;
    bool m_editing = false, m_reload = false;
    desktop::ipc::community::State m_state = desktop::ipc::community::State::Loading;
    std::vector<Option> m_options;
    std::string m_id;
    desktop::ipc::community::TemplateReview m_review;
    std::optional<ServiceJob> m_request;
    ServiceJob m_link;
  };
} // namespace pollen
