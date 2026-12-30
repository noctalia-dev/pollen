#pragma once

#include "core/poll_source.h"
#include "core/text_clipboard.h"
#include "wayland/wayland_extension.h"

#include <chrono>
#include <memory>
#include <variant>
#include <wayland-client.h>

class WaylandConnection;

namespace pollen {
  // Register this extension with the application's poll loop. As with other
  // Wayland data sources, a recipient can close the pipe early (SIGPIPE).
  class Clipboard final : public WaylandExtension, public TextClipboard, public PollSource {
  public:
    explicit Clipboard(WaylandConnection& connection) : m_connection(connection) {}
    void
    onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
    void onGlobalRemove(std::uint32_t name) override;
    void releaseGlobals() override;

    std::optional<std::string> clipboardText() override;
    void setClipboardText(std::string text) override;
    void requestClipboardText(std::function<void(std::optional<std::string>)> callback) override;

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;
    void bindDevice();
    void receiveOffer(wl_data_offer* offer);

    struct Offer {
      std::unique_ptr<wl_data_offer, decltype(&wl_data_offer_destroy)> handle{nullptr, wl_data_offer_destroy};
      std::string mime;
    };
    struct Read {
      std::function<void(std::optional<std::string>)> callback;
      std::string text;
    };
    struct Write {
      std::shared_ptr<const std::string> text;
      std::size_t offset = 0;
    };
    using Clock = std::chrono::steady_clock;
    struct Transfer {
      int fd;
      std::variant<Read, Write> data;
      Clock::time_point deadline = Clock::now() + std::chrono::seconds(10);
    };

    WaylandConnection& m_connection;
    std::uint32_t m_name = 0;
    wl_data_device_manager* m_manager = nullptr;
    wl_data_device* m_device = nullptr;
    wl_data_source* m_source = nullptr;
    std::shared_ptr<const std::string> m_text;
    Offer m_pending, m_selection;
    std::vector<Transfer> m_transfers;
  };
} // namespace pollen
