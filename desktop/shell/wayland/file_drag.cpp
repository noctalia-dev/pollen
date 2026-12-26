#include "shell/wayland/file_drag.h"

#include "core/log.h"
#include "render/codecs/codecs.h"
#include "shell/wayland/clipboard_service.h"
#include "wayland/wayland_connection.h"

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

namespace {
  constexpr Logger kLog("file-drag");
  constexpr std::uint32_t kCopy = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
  constexpr std::uint32_t kMove = WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
  constexpr std::uint32_t kAsk = WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK;

  wl_buffer* iconBuffer(wl_shm* shm, const std::string& path) {
    if (!shm || path.empty()) {
      return nullptr;
    }
    const auto image = codecs::loadImageFile(path, 40);
    if (!image || image->width <= 0 || image->height <= 0 || image->width > 256 || image->height > 256) {
      return nullptr;
    }
    const int size = image->width * image->height * 4;
    const auto& pixels = image->rgba;
    if (pixels.size() != static_cast<std::size_t>(size)) {
      return nullptr;
    }
    // wl_shm ARGB8888 uses native-endian, premultiplied pixels.
    std::vector<std::uint32_t> argb;
    argb.reserve(pixels.size() / 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
      const std::uint32_t alpha = pixels[i + 3];
      argb.push_back(
          (alpha << 24)
          | (pixels[i] * alpha / 255 << 16)
          | (pixels[i + 1] * alpha / 255 << 8)
          | (pixels[i + 2] * alpha / 255)
      );
    }
    g_autofd int fd = memfd_create("pollen-file-drag", MFD_CLOEXEC);
    if (fd < 0 || ::write(fd, argb.data(), pixels.size()) != size) {
      return nullptr;
    }
    auto* pool = wl_shm_create_pool(shm, fd, size);
    auto* buffer =
        wl_shm_pool_create_buffer(pool, 0, image->width, image->height, image->width * 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    return buffer;
  }
} // namespace

struct FileDrag::Offer {
  wl_data_offer* handle;
  bool uris = false;
  bool internal = false;
  std::uint32_t serial = 0;
  std::uint32_t supported = kCopy;
  std::uint32_t action = 0;
  std::optional<FileTransferAction> shortcut;
  wl_surface* surface = nullptr;
  std::optional<Point> point;
  int fd = -1;
  std::string bytes;

  explicit Offer(wl_data_offer* offer) : handle(offer) {
    static const wl_data_offer_listener listener{
        .offer =
            [](void* data, wl_data_offer*, const char* mime) {
              if (mime && std::string_view(mime) == ClipboardFiles::uriList) {
                static_cast<Offer*>(data)->uris = true;
              }
            },
        .source_actions = [](void* data, wl_data_offer*,
                             std::uint32_t actions) { static_cast<Offer*>(data)->supported = actions; },
        .action = [](void* data, wl_data_offer*,
                     std::uint32_t selected) { static_cast<Offer*>(data)->action = selected; },
    };
    wl_data_offer_add_listener(handle, &listener, this);
  }

  ~Offer() {
    if (fd >= 0) {
      ::close(fd);
    }
    wl_data_offer_destroy(handle);
  }
};

FileDrag::FileDrag(WaylandConnection& connection) : m_connection(connection) {}
FileDrag::~FileDrag() = default;

void FileDrag::bind(ClipboardService* clipboard, Handlers handlers) {
  m_clipboard = clipboard;
  m_handlers = std::move(handlers);
}

void FileDrag::onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) {
  if (interface == wl_data_device_manager_interface.name && version >= 3 && !m_manager) {
    m_manager =
        static_cast<wl_data_device_manager*>(wl_registry_bind(registry, name, &wl_data_device_manager_interface, 3));
  }
  if (m_device || !m_manager || !m_connection.seat()) {
    return;
  }
  static const wl_data_device_listener listener{
      .data_offer = [](void* data, wl_data_device*,
                       wl_data_offer* offer) { static_cast<FileDrag*>(data)->m_next = std::make_unique<Offer>(offer); },
      .enter =
          [](void* data, wl_data_device*, std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y,
             wl_data_offer* offer) {
            static_cast<FileDrag*>(data)->enter(
                offer, surface, serial, static_cast<float>(wl_fixed_to_double(x)),
                static_cast<float>(wl_fixed_to_double(y))
            );
          },
      .leave = [](void* data, wl_data_device*) { static_cast<FileDrag*>(data)->leave(); },
      .motion =
          [](void* data, wl_data_device*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
            static_cast<FileDrag*>(data)->move(
                static_cast<float>(wl_fixed_to_double(x)), static_cast<float>(wl_fixed_to_double(y))
            );
          },
      .drop = [](void* data, wl_data_device*) { static_cast<FileDrag*>(data)->drop(); },
      .selection =
          [](void* data, wl_data_device*, wl_data_offer* offer) {
            // ClipboardService already handles selections over ext-data-control.
            if (offer) {
              static_cast<FileDrag*>(data)->m_next.reset();
            }
          },
  };
  m_device = wl_data_device_manager_get_data_device(m_manager, m_connection.seat());
  wl_data_device_add_listener(m_device, &listener, this);
}

void FileDrag::releaseGlobals() {
  m_handlers = {};
  m_next.reset();
  m_hover.reset();
  complete(std::nullopt);
  while (!m_sources.empty()) {
    endSource(m_sources.begin()->first, true);
  }
  if (m_device) {
    wl_data_device_release(m_device);
    m_device = nullptr;
  }
  if (m_manager) {
    wl_data_device_manager_destroy(m_manager);
    m_manager = nullptr;
  }
}

bool FileDrag::start(wl_surface* origin, std::uint32_t serial, const ClipboardFiles& files, const std::string& icon) {
  if (!m_device || !m_clipboard || !origin || !serial || m_active) {
    return false;
  }
  auto uris = files.encode(ClipboardFiles::uriList);
  if (!uris) {
    return false;
  }
  static const wl_data_source_listener listener{
      .target = [](void*, wl_data_source*, const char*) {},
      .send =
          [](void* data, wl_data_source* source, const char* mime, int fd) {
            auto& self = *static_cast<FileDrag*>(data);
            const auto it = self.m_sources.find(source);
            if (self.m_clipboard
                && it != self.m_sources.end()
                && mime
                && std::string_view(mime) == ClipboardFiles::uriList) {
              self.m_clipboard->sendFileList(fd, it->second);
            } else {
              ::close(fd);
            }
          },
      .cancelled = [](void* data, wl_data_source* source) { static_cast<FileDrag*>(data)->endSource(source, true); },
      .dnd_drop_performed = [](void* data,
                               wl_data_source* source) { static_cast<FileDrag*>(data)->endSource(source, false); },
      .dnd_finished = [](void* data, wl_data_source* source) { static_cast<FileDrag*>(data)->endSource(source, true); },
      .action = [](void*, wl_data_source*, std::uint32_t) {},
  };
  m_active = wl_data_device_manager_create_data_source(m_manager);
  m_sources.emplace(m_active, std::move(*uris));
  wl_data_source_add_listener(m_active, &listener, this);
  wl_data_source_offer(m_active, ClipboardFiles::uriList);
  const auto modifiers = m_connection.keyboardModifiers();
  const auto actions = modifiers & KeyMod::Ctrl ? kCopy : modifiers & KeyMod::Shift ? kMove : kCopy | kMove;
  wl_data_source_set_actions(m_active, actions);
  m_buffer = iconBuffer(m_connection.shm(), icon);
  if (m_buffer) {
    m_icon = wl_compositor_create_surface(m_connection.compositor());
  }
  wl_data_device_start_drag(m_device, m_active, origin, m_icon, serial);
  deferExternalPreview();
  return true;
}

void FileDrag::deferExternalPreview() {
  // The initial data-device enter can arrive a frame after start_drag. Crossing between the
  // icon layer and wallpaper also sends leave/enter. Keep the desktop preview through both.
  m_handoff.start(std::chrono::milliseconds(40), [this] {
    if (m_handlers.preview) {
      m_handlers.preview(std::nullopt);
    }
    showIcon(true);
  });
}

void FileDrag::showIcon(bool visible) {
  if (!m_icon || visible == m_visible) {
    return;
  }
  m_visible = visible;
  wl_surface_attach(m_icon, visible ? m_buffer : nullptr, 0, 0);
  wl_surface_damage(m_icon, 0, 0, 256, 256);
  wl_surface_commit(m_icon);
}

void FileDrag::endSource(wl_data_source* source, bool retire) {
  if (m_active == source) {
    m_handoff.stop();
    m_active = nullptr;
    if (m_icon) {
      wl_surface_destroy(m_icon);
      wl_buffer_destroy(m_buffer);
      m_icon = nullptr;
      m_buffer = nullptr;
      m_visible = false;
    }
    if (m_handlers.end && (retire || !m_hover || !m_hover->internal)) {
      m_handlers.end(false);
    }
  }
  // A receiver can request the URI list after the button was released. The file manager performs the move.
  if (retire) {
    wl_data_source_destroy(source);
    m_sources.erase(source);
  }
}

void FileDrag::enter(wl_data_offer* offer, wl_surface* surface, std::uint32_t serial, float x, float y) {
  leave();
  if (!offer || !m_next || m_next->handle != offer) {
    return;
  }
  m_hover = std::move(m_next);
  m_hover->serial = serial;
  m_hover->surface = surface;
  m_hover->internal = m_active != nullptr;
  m_handoff.stop();
  move(x, y);
  wl_data_offer_accept(offer, serial, m_hover->point ? ClipboardFiles::uriList : nullptr);
  modifiersChanged();
}

void FileDrag::modifiersChanged() {
  if (!m_hover || !m_hover->point) {
    return;
  }
  if (m_hover->internal) {
    wl_data_offer_set_actions(m_hover->handle, kCopy | kMove, kCopy);
    return;
  }
  const auto modifiers = m_connection.keyboardModifiers();
  const bool control = modifiers & KeyMod::Ctrl;
  const bool shift = modifiers & KeyMod::Shift;
  const auto available = m_hover->supported & (kCopy | kMove);
  std::uint32_t action = 0;
  m_hover->shortcut.reset();
  if (control) {
    m_hover->shortcut = shift ? FileTransferAction::Link : FileTransferAction::Copy;
    action = available & kCopy;
  } else if (shift) {
    m_hover->shortcut = FileTransferAction::Move;
    action = available & kMove;
  } else if (available) {
    // Only ASK lets the target choose between copy and move after button release.
    action = (m_hover->supported & kAsk) ? kAsk : (available & kCopy) ? kCopy : kMove;
  }
  wl_data_offer_set_actions(m_hover->handle, action, action);
}

void FileDrag::move(float x, float y) {
  if (!m_hover || !m_hover->uris || !m_handlers.target || (!m_hover->internal && m_transfer)) {
    return;
  }
  m_hover->point = m_handlers.target(m_hover->surface, x, y, m_hover->internal);
  if (m_hover->internal) {
    showIcon(!m_hover->point);
    m_handlers.preview(m_hover->point);
  }
}

void FileDrag::leave() {
  if (m_hover && m_hover->internal && m_active) {
    deferExternalPreview();
  }
  m_hover.reset();
}

void FileDrag::drop() {
  if (!m_hover
      || !m_hover->point
      || (m_hover->action != kCopy && m_hover->action != kMove && m_hover->action != kAsk)
      || !m_handlers.drop) {
    leave();
    return;
  }
  if (m_hover->internal) {
    m_handlers.end(true);
    wl_data_offer_finish(m_hover->handle);
    m_hover.reset();
    return;
  }
  // Only the read end is nonblocking. Other clients can write the entire list with a blocking write.
  int pipeFds[2];
  if (m_transfer || ::pipe2(pipeFds, O_CLOEXEC) != 0) {
    leave();
    return;
  }
  m_transfer = std::move(m_hover);
  m_transfer->fd = pipeFds[0];
  g_autofd int writer = pipeFds[1];
  if (fcntl(m_transfer->fd, F_SETFL, O_NONBLOCK) < 0) {
    complete(std::nullopt);
    return;
  }
  wl_data_offer_receive(m_transfer->handle, ClipboardFiles::uriList, writer);
  m_timeout.start(std::chrono::seconds(10), [this] { complete(std::nullopt); });
}

void FileDrag::doAddPollFds(std::vector<pollfd>& fds) {
  if (m_transfer && m_transfer->fd >= 0) {
    fds.push_back({.fd = m_transfer->fd, .events = POLLIN});
  }
}

void FileDrag::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (!m_transfer
      || m_transfer->fd < 0
      || startIdx >= fds.size()
      || fds[startIdx].fd != m_transfer->fd
      || !fds[startIdx].revents) {
    return;
  }
  std::array<char, 16384> buffer{};
  for (;;) {
    const auto count = ::read(m_transfer->fd, buffer.data(), buffer.size());
    if (count > 0) {
      m_transfer->bytes.append(buffer.data(), static_cast<std::size_t>(count));
      if (m_transfer->bytes.size() > ClipboardFiles::maxBytes) {
        complete(std::nullopt);
        return;
      }
    } else if (count == 0) {
      ::close(m_transfer->fd);
      m_transfer->fd = -1;
      m_timeout.stop();
      auto files = ClipboardFiles::parse(ClipboardFiles::uriList, m_transfer->bytes);
      const auto allowed = m_transfer->action == kAsk ? m_transfer->supported : m_transfer->action;
      const Drop drop{
          *m_transfer->point, m_transfer->serial, (allowed & kCopy) != 0, (allowed & kMove) != 0, m_transfer->shortcut
      };
      if (!files || !m_handlers.drop) {
        kLog.warn("discarding unsupported file drop");
        complete(std::nullopt);
      } else if (drop.shortcut && (*drop.shortcut == FileTransferAction::Move ? !drop.canMove : !drop.canCopy)) {
        complete(std::nullopt);
      } else {
        m_handlers.drop(drop, std::move(*files));
      }
      return;
    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return;
    } else if (errno != EINTR) {
      complete(std::nullopt);
      return;
    }
  }
}

void FileDrag::complete(std::optional<FileTransferAction> action) {
  m_timeout.stop();
  if (m_transfer && action) {
    if (m_transfer->action == kAsk) {
      // Wayland has no link action. A link leaves the source in place, like a copy.
      const auto selected = *action == FileTransferAction::Move ? kMove : kCopy;
      wl_data_offer_set_actions(m_transfer->handle, selected, selected);
    }
    wl_data_offer_finish(m_transfer->handle);
  }
  m_transfer.reset();
}
