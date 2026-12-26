#include "core/deferred_call.h"
#include "idle-test-server-protocol.h"
#include "idle/idle_grace_overlay.h"
#include "idle/idle_manager.h"
#include "render/render_context.h"
#include "test_check.h"
#include "wayland/wayland_connection.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <utility>
#include <variant>
#include <vector>
#include <wayland-client.h>
#include <wayland-server.h>

namespace {
  // The private peer identifies notifications by their distinct configured timeouts.
  class IdlePeer {
    wl_display* m_server = wl_display_create();
    wl_display* m_client = nullptr;
    wl_registry* m_registry = nullptr;
    std::map<std::uint32_t, wl_resource*> m_timers;

    static IdlePeer& owner(wl_resource* resource) {
      return *static_cast<IdlePeer*>(wl_resource_get_user_data(resource));
    }

    static void bindNotifier(wl_client* client, void* data, std::uint32_t, std::uint32_t id) {
      auto* notifier = wl_resource_create(client, &ext_idle_notifier_v1_interface, 1, id);
      TEST_CHECK(notifier);
      static const struct ext_idle_notifier_v1_interface implementation{
          .destroy = [](wl_client*, wl_resource* resource) { wl_resource_destroy(resource); },
          .get_idle_notification =
              [](wl_client* requester, wl_resource* resource, std::uint32_t timerId, std::uint32_t timeout,
                 wl_resource*) {
                auto& peer = owner(resource);
                auto* timer = wl_resource_create(requester, &ext_idle_notification_v1_interface, 1, timerId);
                TEST_CHECK(timer && peer.m_timers.emplace(timeout, timer).second);
                ++peer.registrations;
                static const struct ext_idle_notification_v1_interface notification{
                    .destroy = [](wl_client*, wl_resource* resourceToDestroy) {
                      std::erase_if(owner(resourceToDestroy).m_timers, [resourceToDestroy](const auto& entry) {
                        return entry.second == resourceToDestroy;
                      });
                      wl_resource_destroy(resourceToDestroy);
                    },
                };
                wl_resource_set_implementation(timer, &notification, &peer, nullptr);
              },
          .get_input_idle_notification = nullptr,
      };
      wl_resource_set_implementation(notifier, &implementation, data, nullptr);
    }

  public:
    int registrations = 0;

    void attach(WaylandConnection& wayland) {
      TEST_CHECK(m_server);
      TEST_CHECK(wl_global_create(m_server, &ext_idle_notifier_v1_interface, 1, this, bindNotifier));
      TEST_CHECK(wl_global_create(
          m_server, &wl_seat_interface, 1, nullptr, [](wl_client* client, void*, std::uint32_t, std::uint32_t id) {
            auto* seat = wl_resource_create(client, &wl_seat_interface, 1, id);
            TEST_CHECK(seat);
            wl_seat_send_capabilities(seat, 0);
          }
      ));
      int sockets[2];
      TEST_CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0);
      TEST_CHECK(wl_client_create(m_server, sockets[0]));
      m_client = wl_display_connect_to_fd(sockets[1]);
      TEST_CHECK(m_client);
      m_registry = wl_display_get_registry(m_client);
      static const wl_registry_listener listener{
          WaylandConnection::handleGlobal, WaylandConnection::handleGlobalRemove
      };
      TEST_CHECK(wl_registry_add_listener(m_registry, &listener, &wayland) == 0);
      exchange();
      exchange();
    }

    ~IdlePeer() {
      wl_registry_destroy(m_registry);
      wl_display_disconnect(m_client);
      wl_display_destroy_clients(m_server);
      wl_display_destroy(m_server);
    }

    void exchange() {
      TEST_CHECK(wl_display_flush(m_client) >= 0);
      TEST_CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(m_server), 0) >= 0);
      wl_display_flush_clients(m_server);
      pollfd fd{wl_display_get_fd(m_client), POLLIN, 0};
      if (poll(&fd, 1, 0) > 0) {
        TEST_CHECK(wl_display_dispatch(m_client) >= 0);
      }
    }

    bool armed(std::uint32_t timeout) const { return m_timers.contains(timeout); }
    void idle(std::uint32_t timeout) {
      ext_idle_notification_v1_send_idled(m_timers.at(timeout));
      exchange();
    }
    void resume(std::uint32_t timeout) {
      ext_idle_notification_v1_send_resumed(m_timers.at(timeout));
      exchange();
    }
  };

  void drain() {
    for (auto& callback : DeferredCall::takePending()) {
      callback();
    }
  }
} // namespace

int main() {
  using enum IdleActionKind;
  using enum GraceEnd;
  using Events = std::vector<std::variant<GraceEnd, IdleActionKind, std::string>>;
  IdlePeer peer;
  WaylandConnection wayland;
  RenderContext render;
  IdleGraceOverlay overlay;
  overlay.initialize(wayland, &render);
  IdleManager manager;
  Events events;
  int fades = 0;
  TEST_CHECK(manager.initialize(
      wayland,
      [&](const std::string&, std::chrono::milliseconds fade, std::function<void()> done) {
        ++fades;
        overlay.show(fade, std::move(done));
      },
      [&](GraceEnd end) {
        events.emplace_back(end);
        if (end == HoldForLock) {
          overlay.holdOpaque();
        } else {
          overlay.hide();
        }
      }
  ));
  manager.setActionRunner([&](const IdleBehaviorConfig&, const IdleActionRequest& action) {
    if (action.kind == Command) {
      events.emplace_back(action.command);
    } else {
      events.emplace_back(action.kind);
    }
    return true;
  });
  peer.attach(wayland);
  IdleConfig config{
      .behaviors = {
          {.name = "opt-out", .timeoutSeconds = 2, .action = "suspend", .lockBeforeSuspend = false},
          {.name = "lock", .timeoutSeconds = 3, .action = "lock", .resumeCommand = "after-lock"},
          {.name = "screen", .timeoutSeconds = 4, .action = "screen_off", .lockedTimeoutSeconds = 1.25},
          {.name = "custom",
           .timeoutSeconds = 5,
           .action = "command",
           .command = "idle",
           .resumeCommand = "resume",
           .lockedTimeoutSeconds = 2.5},
          {.name = "sleep", .timeoutSeconds = 6, .action = "suspend", .lockedTimeoutSeconds = 7.125},
          {.name = "locked-only", .action = "screen_off", .lockedTimeoutSeconds = 8},
          {.name = "unchanged", .timeoutSeconds = 9, .action = "lock"},
      },
  };
  manager.reload(config);
  peer.exchange();
  TEST_CHECK(!peer.armed(8000));

  // No outputs: completion is queued immediately. Activity wins even if another fade has since started.
  peer.idle(2000);
  auto stale = DeferredCall::takePending();
  peer.resume(2000);
  peer.idle(3000);
  for (auto& callback : stale) {
    callback();
  }
  TEST_CHECK(events == Events{Hide});
  events.clear();
  peer.idle(2000);
  peer.idle(4000);
  peer.idle(5000);
  drain();
  TEST_CHECK(fades == 2 && overlay.holding());
  TEST_CHECK(events == Events{HoldForLock, ScreenOff, "idle", LockAndSuspend});
  events.clear();
  manager.cancelActiveGrace();
  TEST_CHECK(overlay.holding() && events.empty());

  // Only waiting behaviors with changed timeouts restart. Completed actions keep their original listeners.
  const int original = peer.registrations;
  manager.setSessionLocked(true);
  overlay.hide();
  manager.setSessionLocked(true);
  peer.exchange();
  TEST_CHECK(events.empty() && peer.registrations == original + 2);
  TEST_CHECK(peer.armed(7125) && peer.armed(8000) && !peer.armed(6000));
  TEST_CHECK(peer.armed(4000) && peer.armed(5000) && peer.armed(9000));
  peer.resume(5000);
  peer.exchange();
  TEST_CHECK(events == Events{"resume"} && peer.armed(2500) && !peer.armed(5000));
  manager.setSessionLocked(false);
  manager.setSessionLocked(false);
  peer.exchange();
  TEST_CHECK(events == Events{"resume", "after-lock", ScreenOn});
  TEST_CHECK(peer.armed(5000) && peer.armed(6000) && !peer.armed(2500) && !peer.armed(8000));

  events.clear();
  peer.idle(2000);
  drain();
  TEST_CHECK(events == Events{Hide, Suspend} && !overlay.holding());
  events.clear();
  peer.idle(6000);
  peer.idle(9000);
  drain();
  TEST_CHECK(events == Events{HoldForLock, LockAndSuspend});
  overlay.hide();

  // Reload invalidates queued fades. Turning fading off must not delay or change an explicit opt-out.
  events.clear();
  peer.idle(3000);
  config.preActionFadeSeconds = 0;
  manager.reload(config);
  peer.exchange();
  drain();
  TEST_CHECK(events == Events{Hide});
  events.clear();
  peer.idle(2000);
  TEST_CHECK(events == Events{Suspend});

  events.clear();
  config.preActionFadeSeconds = 1;
  manager.reload(config);
  peer.exchange();
  peer.idle(3000);
  manager.setScreenSaverInhibitLocks(1);
  drain();
  TEST_CHECK(events == Events{Hide} && !overlay.holding());
}
