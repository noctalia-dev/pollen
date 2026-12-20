#include "dbus/tray/tray_path_resolver.h"

#include "core/log.h"
#include "dbus/session_bus.h"
#include "dbus/tray/tray_item_properties.h"
#include "util/string_utils.h"

#include <algorithm>
#include <map>
#include <memory>

namespace {

  constexpr Logger kLog("tray");
  constexpr auto kItemInterface = "org.kde.StatusNotifierItem";
  constexpr std::size_t kMaxProbeAttempts = 16;
  constexpr auto kProbeTimeout = std::chrono::milliseconds(80);

  struct Probe {
    SessionBus& bus;
    std::string objectPath;
    std::vector<std::string> candidates;
    std::size_t index = 0;
    std::function<void(std::optional<std::string>)> done;
  };

  void probeNext(const std::shared_ptr<Probe>& state) {
    while (state->index < state->candidates.size()) {
      const auto candidate = state->candidates[state->index++];
      if (candidate.empty() || candidate == "__path_only__") {
        continue;
      }
      try {
        auto proxy = std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(
            state->bus.connection(), sdbus::ServiceName{candidate}, sdbus::ObjectPath{state->objectPath}
        ));
        proxy->callMethodAsync("GetAll")
            .onInterface("org.freedesktop.DBus.Properties")
            .withTimeout(kProbeTimeout)
            .withArguments(kItemInterface)
            .uponReplyInvoke([state, candidate, proxy](
                                 std::optional<sdbus::Error> error, // NOLINT(performance-unnecessary-value-param)
                                 const std::map<std::string, sdbus::Variant>&
                             ) {
              if (error.has_value()) {
                probeNext(state);
                return;
              }
              state->done(candidate);
            });
        return;
      } catch (const sdbus::Error&) {
      }
    }
    kLog.debug(
        "could not resolve bus name for path-only tray item path={} probes={}", state->objectPath,
        state->candidates.size()
    );
    state->done(std::nullopt);
  }

} // namespace

namespace tray {

  std::vector<std::string>
  pathOnlyCandidates(const std::vector<std::string>& names, const std::vector<std::string>& hints) {
    std::vector<std::string> candidates;
    candidates.reserve(std::min(names.size(), kMaxProbeAttempts));
    const auto append = [&candidates](const std::string& candidate) {
      if (candidates.size() < kMaxProbeAttempts && !std::ranges::contains(candidates, candidate)) {
        candidates.push_back(candidate);
      }
    };
    for (const auto& hint : hints) {
      for (const auto& name : names) {
        if (StringUtils::toLower(name).contains(hint)) {
          append(name);
        }
      }
    }
    for (const auto& name : names) {
      if (!name.empty() && name[0] == ':') {
        append(name);
      }
    }
    return candidates;
  }

  void resolvePathOnlyOwner(
      SessionBus& bus, sdbus::IProxy& dbus, const std::string& objectPath,
      std::function<void(std::optional<std::string>)> done
  ) {
    auto hints = pathNameHints(objectPath);
    try {
      dbus.callMethodAsync("ListNames")
          .onInterface("org.freedesktop.DBus")
          .withTimeout(std::chrono::milliseconds(200))
          .uponReplyInvoke([&bus, objectPath, hints = std::move(hints), done = std::move(done)](
                               std::optional<sdbus::Error> error, const std::vector<std::string>& names
                           ) {
            if (error.has_value()) {
              kLog.debug("lazy path-only resolve failed to list dbus names path={} err={}", objectPath, error->what());
              done(std::nullopt);
              return;
            }
            probeNext(
                std::make_shared<Probe>(Probe{
                    .bus = bus,
                    .objectPath = objectPath,
                    .candidates = pathOnlyCandidates(names, hints),
                    .done = done,
                })
            );
          });
    } catch (const sdbus::Error& e) {
      kLog.debug("lazy path-only resolve dispatch failed path={} err={}", objectPath, e.what());
      done(std::nullopt);
    }
  }

} // namespace tray
