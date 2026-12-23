#include "shell/panel/surface_clear_wait.h"

#include "core/deferred_call.h"
#include "core/log.h"

#include <chrono>
#include <utility>
#include <wayland-client-protocol.h>

namespace {

  constexpr Logger kLog("panel");
  constexpr auto kTimeout = std::chrono::milliseconds(250);

} // namespace

SurfaceClearWait::~SurfaceClearWait() { cancel(); }

bool SurfaceClearWait::start(wl_surface* surface, std::function<void()> done) {
  cancel();
  static const wl_callback_listener listener = {.done = &SurfaceClearWait::handleFrame};
  m_frame = wl_surface_frame(surface);
  if (m_frame == nullptr || wl_callback_add_listener(m_frame, &listener, this) != 0) {
    cancel();
    return false;
  }
  m_done = std::move(done);
  m_timeout.start(kTimeout, [this] {
    kLog.warn("panel clear frame timed out; closing before capture");
    const auto callback = std::move(m_done);
    cancel();
    callback();
  });
  return true;
}

void SurfaceClearWait::cancel() {
  m_timeout.stop();
  if (m_frame != nullptr) {
    wl_callback_destroy(m_frame);
    m_frame = nullptr;
  }
  m_done = {};
}

void SurfaceClearWait::handleFrame(void* data, wl_callback* /*callback*/, std::uint32_t /*time*/) {
  auto& self = *static_cast<SurfaceClearWait*>(data);
  auto done = std::move(self.m_done);
  self.cancel();
  DeferredCall::callLater(std::move(done));
}
