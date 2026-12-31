#pragma once

#include "app/page_host.h"
#include "platform/service_job.h"
#include "pollen-desktop-ipc/login.h"

#include <memory>
#include <optional>

class Flex;
class Node;

namespace pollen {
  class LoginPage {
  public:
    explicit LoginPage(PageHost page) : m_page(std::move(page)) {}
    void build(Flex& content, bool refreshed, std::unique_ptr<Node> preferredDisplay);

  private:
    void start(const char* method);
    PageHost m_page;
    std::optional<login::State> m_state;
    ServiceJob m_job;
  };
} // namespace pollen
