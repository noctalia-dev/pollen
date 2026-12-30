#include "appearance.h"
#include "auth/pam_client.h"
#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/files/resource_paths.h"
#include "core/timer_manager.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "i18n/i18n_service.h"
#include "lock/lock_surface.h"
#include "login/config.h"
#include "login/handoff.h"
#include "login/pointer.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/palette.h"
#include "prompt/prompt.h"
#include "render/core/async_texture_cache.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "render/text/font_family.h"
#include "ui/controls/input.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string_view>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>
#include <wayland-client.h>

namespace greeter {
  namespace {
    namespace ipc = pollen::desktop::ipc;

    bool inheritedConnection() {
      const char* value = std::getenv("WAYLAND_SOCKET");
      if (!value) {
        return false;
      }
      const std::string_view text(value);
      int fd = -1;
      const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), fd);
      if (ec != std::errc{} || end != text.data() + text.size() || fd < 0) {
        return false;
      }
      sockaddr_storage address{};
      socklen_t length = sizeof(address);
      int type = 0;
      socklen_t size = sizeof(type);
      return getpeername(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0
          && address.ss_family == AF_UNIX
          && getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0
          && type == SOCK_STREAM;
    }

    class StopSignals {
    public:
      StopSignals() {
        sigset_t mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGINT);
        sigaddset(&mask, SIGTERM);
        sigaddset(&mask, SIGHUP);
        if (sigprocmask(SIG_BLOCK, &mask, nullptr) != 0 || (fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC)) < 0) {
          throw std::runtime_error("Cannot monitor stop signals");
        }
      }
      ~StopSignals() { close(fd); }
      bool requested() const {
        signalfd_siginfo signal{};
        return read(fd, &signal, sizeof(signal)) >= 0 || errno != EAGAIN;
      }
      StopSignals(const StopSignals&) = delete;
      StopSignals& operator=(const StopSignals&) = delete;
      int fd = -1;
    };

    class SessionLock final : public WaylandExtension {
    public:
      enum class State { Pending, Locked, Finished, Unlocking, Unlocked };
      explicit SessionLock(WaylandConnection& connection) : m_wayland(connection) {}

      void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t) override {
        if (!m_manager && interface == ext_session_lock_manager_v1_interface.name) {
          m_manager = static_cast<ext_session_lock_manager_v1*>(
              wl_registry_bind(registry, name, &ext_session_lock_manager_v1_interface, 1)
          );
        }
      }

      void releaseGlobals() override {
        if (m_sync) {
          wl_callback_destroy(std::exchange(m_sync, nullptr));
        }
        if (m_lock) {
          // A destroy request is illegal after locked. Disconnect without granting an unlock.
          wl_proxy_destroy(reinterpret_cast<wl_proxy*>(std::exchange(m_lock, nullptr)));
        }
        if (m_manager) {
          ext_session_lock_manager_v1_destroy(std::exchange(m_manager, nullptr));
        }
      }

      void request() {
        static constexpr ext_session_lock_v1_listener listener{
            .locked = [](void* data,
                         ext_session_lock_v1*) { static_cast<SessionLock*>(data)->m_state = State::Locked; },
            .finished =
                [](void* data, ext_session_lock_v1*) {
                  auto& self = *static_cast<SessionLock*>(data);
                  if (self.m_state == State::Pending) {
                    ext_session_lock_v1_destroy(std::exchange(self.m_lock, nullptr));
                  }
                  self.m_state = State::Finished;
                },
        };
        if (!m_manager
            || !(m_lock = ext_session_lock_manager_v1_lock(m_manager))
            || ext_session_lock_v1_add_listener(m_lock, &listener, this) != 0) {
          throw std::runtime_error("Session lock unavailable");
        }
        if (wl_display_flush(m_wayland.display()) < 0 && errno != EAGAIN) {
          throw std::runtime_error("Cannot request session lock");
        }
      }

      void unlock() {
        ext_session_lock_v1_unlock_and_destroy(std::exchange(m_lock, nullptr));
        m_state = State::Unlocking;
        // The compositor must have processed unlock before the private connection goes away.
        static constexpr wl_callback_listener listener{
            .done = [](void* data, wl_callback*, std::uint32_t) {
              auto& self = *static_cast<SessionLock*>(data);
              wl_callback_destroy(std::exchange(self.m_sync, nullptr));
              self.m_state = State::Unlocked;
            },
        };
        m_sync = wl_display_sync(m_wayland.display());
        if (!m_sync || wl_callback_add_listener(m_sync, &listener, this) != 0) {
          throw std::runtime_error("Cannot synchronize unlock");
        }
      }

      State state() const { return m_state; }
      ext_session_lock_v1* object() const { return m_lock; }

    private:
      WaylandConnection& m_wayland;
      ext_session_lock_manager_v1* m_manager = nullptr;
      ext_session_lock_v1* m_lock = nullptr;
      wl_callback* m_sync = nullptr;
      State m_state = State::Pending;
    };

    class Screen {
    public:
      Screen(Mode mode, WaylandConnection& wayland, SessionLock& lock, RenderContext& render, const LoginConfig& login)
          : m_mode(mode), m_wayland(wayland), m_lock(lock), m_render(render), m_preferences(login.sessions),
            m_pointer(wayland, login.pointer) {
        m_wayland.outputs().setChangeCallback([this] { m_outputsDirty = true; });
        m_wayland.setKeyboardFocusCallback([this](wl_surface*, bool) { focus(); });
        m_wayland.setKeyboardEventCallback([this](const KeyboardEvent& event) {
          if (active()) {
            if (event.pressed) {
              m_prompt->surface()->resumeIfStalled();
            }
            m_prompt->keyboard(event);
          } else {
            m_wayland.stopKeyRepeat();
          }
        });
        m_wayland.setPointerEventCallback([this](const PointerEvent& event) {
          if (event.type == PointerEvent::Type::Enter) {
            m_pointer.enter(event.serial);
          } else if (event.type == PointerEvent::Type::Leave) {
            m_pointer.leave();
          }
          if (event.type == PointerEvent::Type::Button || event.type == PointerEvent::Type::Leave) {
            m_pendingPress.reset();
          }
          if (!active()) {
            return;
          }
          // Movement on either display can wake the shared question. Only the
          // focused display receives input for its controls.
          if (event.type == PointerEvent::Type::Enter || event.type == PointerEvent::Type::Motion) {
            m_prompt->pointerMoved();
          }
          if (event.surface == m_prompt->surface()->wlSurface()) {
            m_prompt->surface()->resumeIfStalled();
            m_prompt->pointer(event);
          } else if (event.type == PointerEvent::Type::Button && event.pressed) {
            // Umbriel sends the press before the keyboard enter on another output.
            m_pendingPress = event;
          }
        });
        m_wayland.setKeyboardLayoutChangeCallback([this] {
          if (m_prompt) {
            m_prompt->indicators();
          }
        });
        m_wayland.setKeyboardModifiersCallback([this](std::uint32_t) {
          if (m_prompt) {
            m_prompt->indicators();
          }
        });
      }

      ~Screen() {
        m_wayland.outputs().setChangeCallback({});
        m_wayland.setKeyboardFocusCallback({});
        m_wayland.setKeyboardEventCallback({});
        m_wayland.setPointerEventCallback({});
        m_wayland.setKeyboardLayoutChangeCallback({});
        m_wayland.setKeyboardModifiersCallback({});
      }

      void setAppearance(Appearance appearance) {
        m_appearance = std::move(appearance);
        if (m_appearance.colors) {
          setResolvedThemeLight(m_appearance.light);
          setPalette(*m_appearance.colors);
        }
        Style::setCornerRadiusScale(m_appearance.cornerRadiusScale);
        Input::setPasswordMaskStyle(
            m_appearance.randomMask ? Input::PasswordMaskStyle::RandomIcons : Input::PasswordMaskStyle::CircleFilled
        );
        m_outputsDirty = true;
      }

      void update() {
        if (!m_lock.object()) {
          return;
        }
        const auto now = std::time(nullptr);
        if (m_outputsDirty) {
          m_outputsDirty = false;
          const auto& outputs = m_wayland.outputs();
          std::erase_if(m_surfaces, [&](auto& entry) {
            if (std::ranges::find(outputs, entry.first, &WaylandOutput::name) != outputs.end()) {
              return false;
            }
            if (m_pendingPress && m_pendingPress->surface == entry.second.wlSurface()) {
              m_pendingPress.reset();
            }
            if (m_prompt) {
              m_prompt->removeDisplay(entry.second);
            }
            return true;
          });
          for (const auto& output : outputs) {
            auto [it, added] = m_surfaces.try_emplace(output.name, m_wayland, m_lock.object(), output);
            auto& surface = it->second;
            if (added) {
              surface.setRenderContext(&m_render);
              if (!surface.initialize()) {
                throw std::runtime_error("Cannot create lock surface");
              }
            }
            surface.updateOutput(output, m_appearance.wallpaper(output.connectorName), m_appearance.panel);
          }
          if (m_surfaces.size() > 1) {
            if (!m_prompt) {
              m_prompt.emplace(m_mode, m_wayland, m_render, m_preferences, m_pointer);
            }
            for (auto& [id, surface] : m_surfaces) {
              m_prompt->addDisplay(surface);
            }
          }
          updateClock(now);
        } else if (now != m_lastTick) {
          // No output event is guaranteed after sleep. A gap also invalidates callbacks armed before sleep.
          if (now < m_lastTick || now - m_lastTick > 1) {
            m_render.invalidateGlyphTexturesNextFrame();
            for (auto& [id, surface] : m_surfaces) {
              surface.wake();
            }
          }
          updateClock(now);
        }
        focus();
        if (m_prompt) {
          m_prompt->updateActive(active());
        }
      }

      void close() {
        m_prompt.reset();
        m_surfaces.clear();
      }

      Prompt* prompt() { return m_prompt ? &*m_prompt : nullptr; }

      void dispatchAuth(const std::vector<pollfd>& fds, std::size_t index) {
        // A keyboard leave can arrive alongside a completed scan in this poll.
        if (!active()) {
          m_prompt->updateActive(false);
        }
        m_prompt->auth().dispatch(fds, index);
        m_prompt->syncStart();
      }

    private:
      void updateClock(std::time_t now) {
        m_lastTick = now;
        const auto clock = m_appearance.clock(now);
        for (auto& [id, surface] : m_surfaces) {
          surface.updateClock(clock);
        }
      }

      bool active() const {
        return m_lock.state() == SessionLock::State::Locked
            && m_prompt
            && m_prompt->surface()
            && m_prompt->surface()->wlSurface() == m_wayland.lastKeyboardSurface();
      }

      void focus() {
        // With a single login output the destination is known before the first buffer
        // earns keyboard focus. Draw the whole card now. Input still requires active().
        if (m_mode == Mode::Login && !m_prompt && m_surfaces.size() == 1) {
          m_prompt.emplace(m_mode, m_wayland, m_render, m_preferences, m_pointer);
          m_prompt->attach(&m_surfaces.begin()->second);
          return;
        }
        if (m_lock.state() != SessionLock::State::Locked || active()) {
          return;
        }
        for (auto& [id, surface] : m_surfaces) {
          if (surface.wlSurface() == m_wayland.lastKeyboardSurface()) {
            if (!m_prompt) {
              m_prompt.emplace(m_mode, m_wayland, m_render, m_preferences, m_pointer);
            }
            m_prompt->attach(&surface);
            if (auto press = std::exchange(m_pendingPress, {}); press && press->surface == surface.wlSurface()) {
              m_prompt->pointer(*press);
            }
            return;
          }
        }
        if (m_prompt) {
          m_prompt->attach(nullptr);
        }
      }

      Mode m_mode;
      WaylandConnection& m_wayland;
      SessionLock& m_lock;
      RenderContext& m_render;
      const SessionPreferences& m_preferences;
      LoginPointer m_pointer;
      Appearance m_appearance;
      bool m_outputsDirty = true;
      std::time_t m_lastTick = 0;
      std::map<std::uint32_t, LockSurface> m_surfaces;
      std::optional<PointerEvent> m_pendingPress;
      std::optional<Prompt> m_prompt;
    };

    LoginConfig loadConfig(Mode mode) {
      auto login = mode == Mode::Login ? LoginConfig::load() : LoginConfig{};
      if (!login.appearance.colors) {
        std::ifstream colors(paths::assetPath("pollen.json"));
        login.appearance.colors = ipc::loadPalette(nlohmann::json::parse(colors), login.appearance.light);
      }
      return login;
    }

    int run(Mode mode) {
      StopSignals stop;
      WaylandConnection wayland;
      auto& lock = wayland.extension<SessionLock>();
      if (!wayland.connect() || !wayland.compositor()) {
        return EXIT_FAILURE;
      }
      lock.request();
      std::jthread loader;
      std::shared_ptr<std::optional<Appearance>> loaded;
      if (mode == Mode::Lock) {
        // Fetch the desktop appearance while EGL and fonts start up. Umbriel confirms
        // the lock only after presenting our first frame, so waiting for it is too late.
        loaded = std::make_shared<std::optional<Appearance>>();
        loader = std::jthread([loaded] {
          DeferredCall::callLater([loaded, result = Appearance::query(ipc::socketPath())] mutable {
            loaded->emplace(std::move(result));
          });
        });
      }

      i18n::Service::instance().init();
      Style::setRtl(i18n::Service::instance().rtl());
      auto login = loadConfig(mode);
      std::atomic_bool graphicsLost = false;
      GlSharedContext shared;
      shared.setGraphicsResetCallback([&](auto) { graphicsLost = true; });
      std::optional<AsyncTextureCache> images;
      std::size_t pendingImages = 0;
      std::vector<AsyncTextureCache::ReadySubscription> preloads;
      // Only connected displays count towards first-frame readiness. Each surface
      // takes its own reference when it lays out the wallpaper.
      const auto preload = [&](const Appearance& appearance) {
        for (const auto& output : wayland.outputs()) {
          const auto& path = appearance.wallpaper(output.connectorName).image;
          if (path.empty()) {
            continue;
          }
          if (!images) {
            images.emplace();
          }
          const ImageDecodeRequest request{.path = path};
          images->acquire(request);
          ++pendingImages;
          preloads.push_back(images->subscribeReady(request, [&images, &pendingImages, request](TextureHandle) {
            if (pendingImages) {
              --pendingImages;
            }
            images->release(request);
          }));
        }
      };
      if (mode == Mode::Login) {
        preload(login.appearance);
      }
      shared.initialize(wayland.display());
      RenderContext render;
      render.initialize(shared);
      render.setTextBaseDirection(Style::rtl());
      Screen screen(mode, wayland, lock, render, login);
      const auto applyAppearance = [&](Appearance appearance) {
        if (!appearance.fallback.image.empty() || std::ranges::any_of(appearance.wallpapers, [](const auto& entry) {
              return !entry.second.image.empty();
            })) {
          if (!images) {
            images.emplace();
          }
          images->initialize(&shared);
          render.setAsyncTextureCache(&*images);
        }
        screen.setAppearance(std::move(appearance));
      };
      if (mode == Mode::Login && !login.appearance.fontFamily.empty()) {
        render.setTextFontFamily(login.appearance.fontFamily);
      }
      render.setTextScale(static_cast<float>(text::pixelsFromPoints(login.appearance.fontSize)) / Style::fontSizeBody);
      applyAppearance(std::move(login.appearance));
      screen.update();
      auto* display = wayland.display();
      if (wl_display_flush(display) < 0 && errno != EAGAIN) {
        return EXIT_FAILURE;
      }

      // Share one deadline across wallpaper decodes. Never hold a lock frame
      // waiting for desktop IPC. A late reply can still update the mapped surfaces.
      const auto imageDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(180);
      using State = SessionLock::State;
      std::vector<pollfd> fds;
      for (;;) {
        if (wl_display_dispatch_pending(display) < 0 || graphicsLost) {
          return EXIT_FAILURE;
        }
        if (lock.state() == State::Finished) {
          wl_display_flush(display);
          return EXIT_FAILURE;
        }
        if (lock.state() == State::Unlocked) {
          return EXIT_SUCCESS;
        }
        if (lock.state() == State::Locked && screen.prompt() && screen.prompt()->complete()) {
          if (stop.requested()) {
            return EXIT_FAILURE;
          }
          // A disconnect triggers prompt recovery. Only an explicit unlock completes sign-in.
          lock.unlock();
          screen.close();
        }
        DeferredCall::drainWakeFd();
        for (auto& task : DeferredCall::takePending()) {
          task();
        }
        if (loaded && *loaded) {
          if (lock.state() == State::Pending) {
            preload(**loaded);
          }
          applyAppearance(std::move(**loaded));
          loaded.reset();
        }
        TimerManager::instance().tick();
        wayland.repeatTick();
        screen.update();
        Surface::drainPendingFrameWork();
        const bool loading = pendingImages && std::chrono::steady_clock::now() < imageDeadline;
        if (!loading) {
          Surface::drainPendingRenders();
        }
        if (graphicsLost) {
          return EXIT_FAILURE;
        }

        fds.clear();
        fds.push_back({wl_display_get_fd(display), POLLIN, 0});
        fds.push_back({stop.fd, POLLIN, 0});
        fds.push_back({DeferredCall::wakeFd(), POLLIN, 0});
        const auto imageIndex = images ? images->addPollFds(fds) : 0;
        auto* prompt = lock.state() == State::Locked ? screen.prompt() : nullptr;
        const auto authIndex = prompt ? prompt->auth().addPollFds(fds) : 0;
        const auto revision = prompt ? prompt->revision() : 0;
        using namespace std::chrono;
        const auto now = system_clock::now();
        int timeout = static_cast<int>(ceil<milliseconds>(floor<seconds>(now) + seconds(1) - now).count());
        for (const auto t :
             {TimerManager::instance().pollTimeoutMs(), wayland.repeatPollTimeoutMs(),
              prompt ? prompt->auth().pollTimeoutMs() : -1}) {
          if (t >= 0) {
            timeout = std::min(timeout, t);
          }
        }
        if (loading) {
          timeout = std::min(
              timeout,
              static_cast<int>(
                  std::max<std::int64_t>(0, ceil<milliseconds>(imageDeadline - steady_clock::now()).count())
              )
          );
        }
        if (Surface::hasPendingFrameWork() || (!loading && Surface::hasPendingRenders())) {
          timeout = 0;
        }
        if (wl_display_prepare_read(display) != 0) {
          continue;
        }
        if (wl_display_flush(display) < 0) {
          if (errno != EAGAIN) {
            wl_display_cancel_read(display);
            return EXIT_FAILURE;
          }
          fds[0].events |= POLLOUT;
        }
        if (poll(fds.data(), fds.size(), timeout) < 0) {
          const int error = errno;
          wl_display_cancel_read(display);
          if (error == EINTR) {
            continue;
          }
          return EXIT_FAILURE;
        }
        if (fds[1].revents || (fds[0].revents & (POLLHUP | POLLERR | POLLNVAL))) {
          wl_display_cancel_read(display);
          return EXIT_FAILURE;
        }
        if (fds[0].revents & POLLIN) {
          if (wl_display_read_events(display) < 0 || wl_display_dispatch_pending(display) < 0) {
            return EXIT_FAILURE;
          }
        } else {
          wl_display_cancel_read(display);
        }
        // Give Escape and account changes priority. A replacement attempt can reuse the old fd number.
        if (prompt && lock.state() == State::Locked && prompt->revision() == revision) {
          screen.dispatchAuth(fds, authIndex);
        }
        if (images) {
          images->dispatch(fds, imageIndex);
        }
      }
    }
  } // namespace
} // namespace greeter

int main(int argc, char** argv) {
  using namespace greeter;
  const std::string_view arg = argc == 2 ? argv[1] : "";
  if (arg == "--login" && !PamClient::loginSocket()) {
    std::fputs("pollen-greeter: --login requires a socket path from pollen-login.\n", stderr);
    return EXIT_FAILURE;
  }
  if (arg == "--handoff" ? ::geteuid() == 0 : ((arg != "--lock" && arg != "--login") || !inheritedConnection())) {
    std::fputs("Usage: pollen-greeter (--lock | --login) on an inherited Wayland connection\n", stderr);
    return EXIT_FAILURE;
  }
  // A Wayland debug trace includes raw key events. Neither it nor a core file should retain input.
  if (unsetenv("WAYLAND_DEBUG") != 0 || prctl(PR_SET_DUMPABLE, 0) < 0) {
    return EXIT_FAILURE;
  }
  std::setlocale(LC_CTYPE, "");
  std::setlocale(LC_TIME, "");
  std::setlocale(LC_MESSAGES, "");
  std::signal(SIGPIPE, SIG_IGN);
  try {
    setApplicationIdentity({.name = "pollen-greeter", .envPrefix = "POLLEN_GREETER"});
    if (arg == "--handoff") {
      return writeHandoff(loadConfig(Mode::Login).appearance, stdout) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return run(arg == "--lock" ? Mode::Lock : Mode::Login);
  } catch (const std::exception&) {
    std::fputs("pollen-greeter: Cannot display the secure prompt.\n", stderr);
    return EXIT_FAILURE;
  }
}
