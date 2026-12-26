#pragma once

#include "screenshot/captured_image.h"
#include "wayland/wayland_extension.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

struct umbriel_screen_capture_manager_v1;
struct umbriel_screenshot_handler_v1;
struct ext_foreign_toplevel_handle_v1;
class WaylandConnection;

namespace screenshot {
  struct CaptureOptions;

  // Global logical coordinates.
  struct Region {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
  };

  // What the region confirm bar asked for; matches the protocol's action enum.
  enum class ConfirmAction : std::uint8_t { None, ForceClipboard, ForceSave };

  // One image (every kind but Outputs and PickColor).
  struct CapturedFrame {
    RgbaImage image;
    CapturedCursor cursor;
    ConfirmAction action = ConfirmAction::None;
  };

  // Kind::Outputs: one frozen image per output.
  struct CapturedOutputs {
    std::vector<FrozenOutput> frozen;
  };

  // Kind::PickColor.
  struct PickedColor {
    std::uint32_t rgb = 0;
  };

  using Capture = std::variant<CapturedFrame, CapturedOutputs, PickedColor>;

  class ScreenCaptureClient final : public WaylandExtension {
  public:
    enum class Kind : std::uint32_t { Output, Desktop, Window, Region, PickOutput, Outputs, PickColor };
    enum class Failure : std::uint8_t { Cancelled, Failed };
    // `region` is the final selection of a confirmed or cancelled Kind::Region request.
    using Completion = std::function<void(Kind, std::optional<Region> region, std::expected<Capture, Failure>)>;
    // Umbriel's own screenshot actions, delivered by the desktop.
    struct Handler {
      std::function<void(bool locked)> started;
      std::function<void()> unavailable;
    };

    explicit ScreenCaptureClient(WaylandConnection& wayland) : m_wayland(wayland) {}
    void
    onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
    void onGlobalRemove(std::uint32_t name) override;
    void releaseGlobals() override;

    void setCompletion(Completion completion);
    bool request(
        Kind kind, const std::string& connector, const CaptureOptions& options, Region initial,
        ext_foreign_toplevel_handle_v1* window = nullptr
    );
    bool enabled() const { return m_manager != nullptr; }
    void setHandler(Handler handler);
    // Take over Umbriel's screenshot actions with these options, or replace the options.
    void handleActions(const CaptureOptions& options, Region initial);

  private:
    struct Part {
      std::string output;
      RgbaImage image;
      screenshot::CapturedCursor cursor;
    };
    void addFrame(const char* output, std::uint32_t width, std::uint32_t height);
    std::optional<Capture> importFrames(int fd, ConfirmAction action);
    void complete(std::uint32_t serial, std::expected<Capture, Failure> result);
    bool current(std::uint32_t serial) const { return m_pending && serial == m_serial; }
    void bindHandler(wl_registry* registry, std::uint32_t name);
    void begin(std::uint32_t serial, Kind kind);

    WaylandConnection& m_wayland;
    umbriel_screen_capture_manager_v1* m_manager = nullptr;
    umbriel_screenshot_handler_v1* m_actionHandler = nullptr;
    std::uint32_t m_name = 0;
    std::uint32_t m_handlerName = 0;
    std::uint32_t m_serial = 0;
    std::uint32_t m_requestSerial = 0;
    Kind m_kind = Kind::Output;
    std::vector<Part> m_parts;
    std::optional<Region> m_region;
    std::size_t m_bytes = 0;
    bool m_invalid = false;
    bool m_pending = false;
    bool m_handlerRefused = false;
    Completion m_completion;
    Handler m_handler;
  };

} // namespace screenshot
