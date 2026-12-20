#pragma once

#include "wayland/wayland_extension.h"

class WaylandConnection;
struct ext_foreign_toplevel_image_capture_source_manager_v1;
struct ext_image_copy_capture_manager_v1;
// Foreign toplevel thumbnails for the window switcher.
class ImageCaptureGlobals final : public WaylandExtension {
public:
  explicit ImageCaptureGlobals(WaylandConnection& connection);

  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;

  ext_image_copy_capture_manager_v1* copyCaptureManager() const noexcept { return m_copyCaptureManager; }
  ext_foreign_toplevel_image_capture_source_manager_v1* foreignToplevelSourceManager() const noexcept {
    return m_foreignToplevelSourceManager;
  }

private:
  ext_image_copy_capture_manager_v1* m_copyCaptureManager = nullptr;
  ext_foreign_toplevel_image_capture_source_manager_v1* m_foreignToplevelSourceManager = nullptr;
};
