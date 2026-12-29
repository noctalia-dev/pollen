#pragma once

#include "render/core/image_resize.h"
#include "render/core/rgba_image.h"

#include <functional>
#include <memory>
#include <string_view>

class WaylandConnection;

// One damage-driven toplevel stream. Destroying it cancels any in-flight frame.
// An empty image clears the last thumbnail if capture stops or is denied.
class WindowCapture {
public:
  using OnImage = std::function<void(RgbaImage)>;
  WindowCapture(
      WaylandConnection& wayland, std::string_view identifier, ImageExtent source, double sourceScale,
      ImageExtent limit, OnImage onImage
  );
  ~WindowCapture();

private:
  struct Session;
  std::unique_ptr<Session> m_session;
};
