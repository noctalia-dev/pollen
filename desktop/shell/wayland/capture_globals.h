#pragma once

#include "core/poll_source.h"
#include "wayland/wayland_extension.h"

#include <functional>
#include <memory>
#include <string>

struct _GThreadPool;
class WaylandConnection;
struct ext_image_copy_capture_session_v1;
struct wl_shm;

// Foreign toplevel capture and shared thumbnail workers.
class ImageCaptureGlobals final : public WaylandExtension, public PollSource {
public:
  explicit ImageCaptureGlobals(WaylandConnection& connection);
  ~ImageCaptureGlobals() override;

  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;
  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;
  bool resizeAsync(std::function<void()> job);

  struct Stream {
    const std::string identifier;
    std::int32_t factor;
    virtual void start(wl_shm* shm, ext_image_copy_capture_session_v1* session) = 0;
    virtual void fail() = 0;

  protected:
    Stream(std::string_view id, std::int32_t initialFactor) : identifier(id), factor(initialFactor) {}
    ~Stream() = default;
  };

  void attach(Stream& stream);
  void detach(Stream& stream);
  bool rescale(Stream& stream, std::int32_t factor);

private:
  struct Managers;
  struct Scaled;
  void doAddPollFds(std::vector<pollfd>& fds) override;
  void disconnected();

  WaylandConnection& m_connection;
  _GThreadPool* m_workers = nullptr;
  std::unique_ptr<Managers> m_native;
  std::unique_ptr<Scaled> m_scaled;
  bool m_hasScale = false;
};
