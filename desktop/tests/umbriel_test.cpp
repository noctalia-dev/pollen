#include "shell/smart_auto_hide.h"
#include "test_check.h"
#include "umbriel/event_stream.h"

#include <cstdlib>
#include <cstring>
#include <nlohmann/json.hpp>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-server.h>

namespace {
  using nlohmann::json;
  using shell::smart_auto_hide::smartWantsPinnedVisible;

  void testOutputs(umbriel::DesktopState& state, WaylandOutputs& outputs) {
    auto* server = wl_display_create();
    TEST_CHECK(server);
    char names[][5] = {"DP-1", "DP-2"};
    for (auto& name : names) {
      TEST_CHECK(wl_global_create(
          server, &wl_output_interface, 4, name,
          [](wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            auto* resource = wl_resource_create(client, &wl_output_interface, static_cast<int>(version), id);
            TEST_CHECK(resource);
            wl_output_send_name(resource, static_cast<const char*>(data));
            wl_output_send_done(resource);
          }
      ));
    }
    int sockets[2];
    TEST_CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) == 0);
    TEST_CHECK(wl_client_create(server, sockets[0]));
    auto* client = wl_display_connect_to_fd(sockets[1]);
    TEST_CHECK(client);
    auto* registry = wl_display_get_registry(client);
    static const wl_registry_listener listener{
        .global = [](
                      void* data, wl_registry* source, std::uint32_t id, const char* type, std::uint32_t version
                  ) { static_cast<WaylandOutputs*>(data)->bindGlobal(source, id, type, version); },
        .global_remove = [](void* data, wl_registry*,
                            std::uint32_t id) { static_cast<WaylandOutputs*>(data)->removeGlobal(id); }
    };
    TEST_CHECK(wl_registry_add_listener(registry, &listener, &outputs) == 0);
    // Exchange the registry globals, then the names of the bound outputs.
    for (int i = 0; i < 2; ++i) {
      TEST_CHECK(wl_display_flush(client) >= 0);
      TEST_CHECK(wl_event_loop_dispatch(wl_display_get_event_loop(server), 0) == 0);
      wl_display_flush_clients(server);
      pollfd fd{wl_display_get_fd(client), POLLIN, 0};
      TEST_CHECK(poll(&fd, 1, 1000) == 1);
      TEST_CHECK(wl_display_dispatch(client) >= 0);
    }
    TEST_CHECK(outputs.size() == 2);
    auto* first = outputs[0].output;
    auto* second = outputs[1].output;
    int changes = 0;
    wl_output* observedFocus = nullptr;
    state.setWorkspaceChangeCallback([&] {
      observedFocus = state.preferredInteractiveOutput();
      ++changes;
    });
    json workspaces = {
        {{"id", "42"},
         {"index", 1},
         {"output", "DP-1"},
         {"name", "main"},
         {"active", true},
         {"focused", true},
         {"occupied", true},
         {"urgent", false}},
        {{"id", "43"},
         {"index", 1},
         {"output", "DP-2"},
         {"name", "other"},
         {"active", true},
         {"focused", false},
         {"occupied", false},
         {"urgent", false}}
    };
    state.handleEvent("workspaces", workspaces);
    TEST_CHECK(state.preferredInteractiveOutput() == first);
    workspaces[0]["focused"] = false;
    workspaces[1]["focused"] = true;
    state.handleEvent("workspaces", workspaces);
    state.handleEvent("workspaces", workspaces);
    TEST_CHECK(changes == 2 && observedFocus == second);
    TEST_CHECK(!state.workspaces(first).at(0).focused && state.workspaces(second).at(0).focused);
    workspaces[1]["layout"] = "master";
    workspaces[1]["named"] = true;
    state.handleEvent("workspaces", workspaces);
    TEST_CHECK(changes == 3 && state.focusedWorkspace() && state.focusedWorkspace()->id == "43");
    TEST_CHECK(state.focusedWorkspace()->named && !state.workspaces(first).at(0).named);
    TEST_CHECK(state.focusedWorkspace()->layout == umbriel::Layout::Master);
    workspaces[1]["layout"] = "unknown";
    state.handleEvent("workspaces", workspaces);
    TEST_CHECK(!state.focusedWorkspace()->layout && !state.cycleWorkspaceLayout(true));
    TEST_CHECK(!smartWantsPinnedVisible(state, first));

    json windows = {
        {{"id", "a"}, {"workspace", "42"}, {"output", "DP-1"}, {"minimized", true}, {"minimizable", true}},
        {{"id", "b"},
         {"workspace", nullptr},
         {"output", "DP-2"},
         {"scratchpad", "term"},
         {"visible", true},
         {"minimized", false},
         {"minimizable", false}}
    };
    state.handleEvent("windows", windows);
    TEST_CHECK(smartWantsPinnedVisible(state, first));
    TEST_CHECK(state.windows(second).empty() && !smartWantsPinnedVisible(state, second));
    windows[0]["minimized"] = false;
    windows[1]["visible"] = false;
    state.handleEvent("windows", windows);
    TEST_CHECK(!smartWantsPinnedVisible(state, first) && smartWantsPinnedVisible(state, second));
    state.handleEvent("overview", {{"open", true}, {"mode", "switcher"}});
    TEST_CHECK(!smartWantsPinnedVisible(state, first));
    state.handleEvent("overview", {{"open", true}, {"mode", "workspaces"}});
    TEST_CHECK(smartWantsPinnedVisible(state, first));

    windows[1] = {{"id", "c"}, {"workspace", "43"}, {"output", "DP-2"}, {"minimized", false}, {"minimizable", true}};
    state.handleEvent("windows", windows);
    TEST_CHECK(state.windows(second).at(0).windowId == "c");
    // Both workspaces remember a window after the panel takes keyboard focus.
    windows[0]["focused"] = true;
    windows[1]["focused"] = true;
    windows[1]["floating"] = true;
    windows[1]["maximized"] = true;
    state.handleEvent("windows", windows);
    TEST_CHECK(!state.focusedWindowId() && state.workspaceWindow() && state.workspaceWindow()->windowId == "c");
    TEST_CHECK(state.workspaceWindow()->floating && state.workspaceWindow()->maximized);
    windows[1]["focused"] = false;
    state.handleEvent("windows", windows);
    TEST_CHECK(!state.workspaceWindow());
    outputs.removeGlobal(outputs[1].name);
    TEST_CHECK(state.preferredInteractiveOutput() == first);
    TEST_CHECK(state.windows(second).empty());
    const auto remaining = state.windows(first);
    TEST_CHECK(remaining.size() == 1 && remaining.front().windowId == "a");
    const int beforeReset = changes;
    state.reset();
    TEST_CHECK(changes == beforeReset + 1 && !state.isOverviewOpen() && state.workspaces(first).empty());
    state.setWorkspaceChangeCallback({});
    outputs.release();
    wl_registry_destroy(registry);
    wl_display_disconnect(client);
    wl_display_destroy_clients(server);
    wl_display_destroy(server);
  }

  void dispatchDesktop(umbriel::EventStream& stream) {
    std::vector<pollfd> fds;
    stream.addPollFds(fds);
    TEST_CHECK(fds.size() == 1 && poll(fds.data(), fds.size(), 1000) == 1);
    stream.dispatch(fds, 0);
  }

  void testSubscriptions(umbriel::DesktopState& state) {
    char dir[] = "/tmp/pollen-umbriel-XXXXXX";
    TEST_CHECK(mkdtemp(dir));
    const std::string path = std::string(dir) + "/ipc";
    TEST_CHECK(setenv("UMBRIEL_SOCKET", path.c_str(), 1) == 0);
    sockaddr_un address{.sun_family = AF_UNIX};
    TEST_CHECK(path.size() < sizeof(address.sun_path));
    std::memcpy(address.sun_path, path.data(), path.size());
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    TEST_CHECK(listener >= 0);
    TEST_CHECK(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    TEST_CHECK(listen(listener, 2) == 0);
    auto acceptRequest = [&](std::string_view command, const json& args = nullptr) {
      const int peer = accept(listener, nullptr, nullptr);
      TEST_CHECK(peer >= 0);
      char request[512];
      const auto size = recv(peer, request, sizeof(request), MSG_DONTWAIT);
      TEST_CHECK(size > 0 && request[size - 1] == '\n');
      const auto message = json::parse(request, request + size);
      TEST_CHECK(message.at("cmd") == command);
      if (!args.is_null()) {
        TEST_CHECK(message.at("args") == args);
      }
      return peer;
    };
    auto publish = [](int peer, std::string_view data) {
      TEST_CHECK(send(peer, data.data(), data.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(data.size()));
    };
    std::vector<std::string> announced;
    state.setSubmapChangeCallback([&](bool changed) {
      if (changed) {
        announced.emplace_back(state.submap());
      }
    });
    umbriel::EventStream desktop(state);
    int peer = acceptRequest("subscribe");
    publish(peer, R"({"event":"submap","data":null}
{"event":"submap","data":"resize"}
{"event":"submap","data":"resize"}
{"event":"submap","data":"move"}
{"event":"submap","data":null}
{"event":"submap","data":"resize"}
)");
    dispatchDesktop(desktop);
    TEST_CHECK(state.submap() == "resize");
    TEST_CHECK((announced == std::vector<std::string>{"resize", "move", "", "resize"}));
    bool refused = false;
    pollen::umbriel::ipc::EventConnection slow({"windows"}, [&](std::string_view event, json&&) {
      refused = event == "windows";
      return false;
    });
    const int slowPeer = acceptRequest("subscribe");
    constexpr std::string_view windows =
        R"({"event":"windows","data":[{"id":"a","workspace":"42","active":true,"minimized":false,"minimizable":true}]}
)";
    publish(slowPeer, windows);
    slow.dispatch(POLLIN);
    TEST_CHECK(refused && slow.fd() < 0);
    close(slowPeer);
    publish(peer, windows);
    publish(peer, R"({"event":"keyboard_layout","data":{"names":["English","French"],"current_index":1}}
{"event":"overview","data":{"open":true,"mode":"workspaces"}}
)");
    dispatchDesktop(desktop);
    TEST_CHECK(state.focusedWindowId() == "a" && state.isOverviewOpen());
    TEST_CHECK(state.keyboardLayout() && state.keyboardLayout()->currentName() == "French");
    close(peer);
    dispatchDesktop(desktop);
    TEST_CHECK(state.submap().empty() && announced.size() == 4);
    TEST_CHECK(
        !state.focusedWindowId() && state.windows().empty() && !state.isOverviewOpen() && !state.keyboardLayout()
    );
    // Keep only the latest desktop choices while disconnected. A missing reply must not stall subscriptions.
    desktop.setXwaylandSettings("Previous 11", "First");
    desktop.setXwaylandSettings("Example Sans 11.25", "Second");
    const int timeout = desktop.pollTimeoutMs();
    TEST_CHECK(timeout >= 0 && poll(nullptr, 0, timeout) == 0);
    desktop.dispatch({}, 0);
    peer = acceptRequest("subscribe");
    close(acceptRequest("xwayland-settings", {"Example Sans 11.25", "Second"}));
    desktop.setXwaylandSettings("Example Sans 11.25", "Second");
    pollfd pending{listener, POLLIN, 0};
    TEST_CHECK(poll(&pending, 1, 0) == 0);
    publish(
        peer,
        R"({"event":"windows","data":[{"id":"b","workspace":"43","active":true,"minimized":false,"minimizable":true}]}
{"event":"keyboard_layout","data":{"names":["English","French"],"current_index":0}}
{"event":"submap","data":"resize"}
)"
    );
    dispatchDesktop(desktop);
    TEST_CHECK(state.focusedWindowId() == "b" && state.windows().at(0).workspaceId == "43");
    TEST_CHECK(state.keyboardLayout() && state.keyboardLayout()->currentName() == "English");
    TEST_CHECK(state.submap() == "resize" && announced.size() == 4);
    state.setSubmapChangeCallback({});
    close(peer);
    close(listener);
    TEST_CHECK(unlink(path.c_str()) == 0 && rmdir(dir) == 0);
  }
} // namespace

int main() {
  WaylandConnection wayland;
  umbriel::DesktopState state(wayland);
  int changes = 0;
  state.setKeyboardLayoutChangeCallback([&] { ++changes; });
  json layout{{"names", {"English", "French"}}, {"current_index", 1}};
  state.handleEvent("keyboard_layout", layout);
  state.handleEvent("keyboard_layout", layout);
  TEST_CHECK(changes == 1 && state.keyboardLayout()->currentName() == "French");
  state.handleEvent("keyboard_layout", nullptr);
  TEST_CHECK(changes == 2 && !state.keyboardLayout());
  state.handleEvent("keyboard_layout", layout);
  TEST_CHECK(changes == 3 && state.keyboardLayout() && state.keyboardLayout()->currentName() == "French");
  layout["current_index"] = 2;
  state.handleEvent("keyboard_layout", layout);
  TEST_CHECK(!state.keyboardLayout());
  testOutputs(state, wayland.outputs());
  testSubscriptions(state);
  TEST_CHECK(changes == 7);
}
