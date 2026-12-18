#include "window/platform/clipboard.h"

#include "ui/controls/input.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <glib-unix.h>
#include <unistd.h>
#include <utility>

namespace pollen {
  namespace {
    constexpr std::array textTypes{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};

    auto preference(const char* type) {
      return std::ranges::find_if(textTypes, [type](const char* name) { return g_ascii_strcasecmp(type, name) == 0; });
    }
  } // namespace

  void
  Clipboard::onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) {
    if (!m_manager && interface == wl_data_device_manager_interface.name) {
      m_manager = static_cast<wl_data_device_manager*>(
          wl_registry_bind(registry, name, &wl_data_device_manager_interface, std::min(version, 2U))
      );
      m_name = name;
    }
    if (m_manager && !m_device && m_connection.seat()) {
      bindDevice();
    }
  }

  void Clipboard::bindDevice() {
    static constexpr wl_data_device_listener listener{
        .data_offer = [](void* data, wl_data_device*,
                         wl_data_offer* offer) { static_cast<Clipboard*>(data)->receiveOffer(offer); },
        .enter =
            [](void* data, wl_data_device*, std::uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t, wl_data_offer*) {
              // A drag offer shares the device but must never replace the clipboard.
              static_cast<Clipboard*>(data)->m_pending = {};
            },
        .leave = [](void*, wl_data_device*) {},
        .motion = [](void*, wl_data_device*, std::uint32_t, wl_fixed_t, wl_fixed_t) {},
        .drop = [](void*, wl_data_device*) {},
        .selection =
            [](void* data, wl_data_device*, wl_data_offer* offer) {
              auto& self = *static_cast<Clipboard*>(data);
              self.m_selection = offer ? std::exchange(self.m_pending, {}) : Offer{};
            },
    };
    m_device = wl_data_device_manager_get_data_device(m_manager, m_connection.seat());
    wl_data_device_add_listener(m_device, &listener, this);
    Input::setTextClipboard(this);
  }

  void Clipboard::receiveOffer(wl_data_offer* offer) {
    static constexpr wl_data_offer_listener listener{
        .offer =
            [](void* data, wl_data_offer*, const char* type) {
              auto& mime = static_cast<Offer*>(data)->mime;
              if (preference(type) < preference(mime.c_str())) {
                mime = type;
              }
            },
        .source_actions = nullptr,
        .action = nullptr,
    };
    // Wayland announces the MIME types immediately before selection or enter.
    m_pending.handle.reset(offer);
    wl_data_offer_add_listener(offer, &listener, &m_pending);
  }

  std::optional<std::string> Clipboard::clipboardText() { return m_text ? std::optional(*m_text) : std::nullopt; }

  void Clipboard::setClipboardText(std::string text) {
    static constexpr wl_data_source_listener listener{
        .target = [](void*, wl_data_source*, const char*) {},
        .send =
            [](void* data, wl_data_source*, const char* type, int fd) {
              auto& self = *static_cast<Clipboard*>(data);
              if (preference(type) == textTypes.end() || !g_unix_set_fd_nonblocking(fd, true, nullptr)) {
                close(fd);
                return;
              }
              self.m_transfers.push_back({fd, Write{self.m_text}});
            },
        .cancelled =
            [](void* data, wl_data_source* source) {
              auto& self = *static_cast<Clipboard*>(data);
              wl_data_source_destroy(source);
              self.m_source = nullptr;
              self.m_text.reset();
            },
        .dnd_drop_performed = nullptr,
        .dnd_finished = nullptr,
        .action = nullptr,
    };
    if (!m_device || !m_connection.lastKeyboardSurface()) {
      return;
    }
    if (m_source) {
      wl_data_source_destroy(m_source);
    }
    m_source = wl_data_device_manager_create_data_source(m_manager);
    m_text = std::make_shared<const std::string>(std::move(text));
    wl_data_source_add_listener(m_source, &listener, this);
    for (const char* type : textTypes) {
      wl_data_source_offer(m_source, type);
    }
    wl_data_device_set_selection(m_device, m_source, m_connection.lastInputSerial());
  }

  void Clipboard::requestClipboardText(std::function<void(std::optional<std::string>)> callback) {
    if (m_text || m_selection.mime.empty()) {
      callback(clipboardText());
      return;
    }
    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) != 0) {
      callback(std::nullopt);
      return;
    }
    if (!g_unix_set_fd_nonblocking(pipeFds[0], true, nullptr)) {
      close(pipeFds[0]);
      close(pipeFds[1]);
      callback(std::nullopt);
      return;
    }
    wl_data_offer_receive(m_selection.handle.get(), m_selection.mime.c_str(), pipeFds[1]);
    close(pipeFds[1]);
    m_transfers.push_back({pipeFds[0], Read{std::move(callback), {}}});
  }

  void Clipboard::doAddPollFds(std::vector<pollfd>& fds) {
    for (const auto& transfer : m_transfers) {
      const short events = std::holds_alternative<Read>(transfer.data) ? POLLIN : POLLOUT;
      fds.push_back({transfer.fd, events, 0});
    }
  }

  int Clipboard::pollTimeoutMs() const {
    if (m_transfers.empty()) {
      return -1;
    }
    const auto remaining = m_transfers.front().deadline - Clock::now();
    return std::max(0, static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count()));
  }

  void Clipboard::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    constexpr std::size_t maxBytes = 4 * 1024 * 1024;
    const auto now = Clock::now();
    for (auto i = m_transfers.size(); i-- > 0;) {
      auto& transfer = m_transfers[i];
      std::optional<std::string> result;
      if (now < transfer.deadline) {
        if (!fds[startIdx + i].revents) {
          continue;
        }
        ssize_t count;
        if (auto* paste = std::get_if<Read>(&transfer.data)) {
          std::array<char, 16384> buffer;
          count = read(transfer.fd, buffer.data(), buffer.size());
          if (count > 0) {
            const auto bytes = static_cast<std::size_t>(count);
            if (paste->text.size() + bytes <= maxBytes) {
              paste->text.append(buffer.data(), bytes);
              continue;
            }
          } else if (
              count == 0 && !paste->text.empty() && g_utf8_validate_len(paste->text.data(), paste->text.size(), nullptr)
          ) {
            result = std::move(paste->text);
          }
        } else {
          auto& copy = std::get<Write>(transfer.data);
          count = write(transfer.fd, copy.text->data() + copy.offset, copy.text->size() - copy.offset);
          if (count > 0) {
            copy.offset += static_cast<std::size_t>(count);
            if (copy.offset < copy.text->size()) {
              continue;
            }
          }
        }
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
          continue;
        }
      }
      close(transfer.fd);
      auto data = std::move(transfer.data);
      m_transfers.erase(m_transfers.begin() + static_cast<std::ptrdiff_t>(i));
      if (auto* paste = std::get_if<Read>(&data)) {
        paste->callback(std::move(result));
      }
    }
  }

  void Clipboard::onGlobalRemove(std::uint32_t name) {
    if (name == m_name) {
      releaseGlobals();
    }
  }

  void Clipboard::releaseGlobals() {
    Input::setTextClipboard(nullptr);
    for (auto& transfer : m_transfers) {
      close(transfer.fd);
      if (auto* paste = std::get_if<Read>(&transfer.data)) {
        paste->callback(std::nullopt);
      }
    }
    m_transfers.clear();
    m_pending = {};
    m_selection = {};
    m_text.reset();
    if (m_source) {
      wl_data_source_destroy(std::exchange(m_source, nullptr));
    }
    if (m_device) {
      if (wl_data_device_get_version(m_device) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION) {
        wl_data_device_release(m_device);
      } else {
        wl_data_device_destroy(m_device);
      }
      m_device = nullptr;
    }
    if (m_manager) {
      wl_data_device_manager_destroy(std::exchange(m_manager, nullptr));
    }
    m_name = 0;
  }
} // namespace pollen
