#include "capture/screenshot_service.h"

#include "capture/screenshot_compose.h"
#include "capture/screenshot_delivery.h"
#include "capture/screenshot_geometry.h"
#include "capture/screenshot_region_overlay.h"
#include "config/color_spec.h"
#include "config/config_service.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notification.h"
#include "notification/notification_manager.h"
#include "pipewire/sound_player.h"
#include "render/codecs/image_encoder.h"
#include "render/core/image_decoder.h"
#include "render/core/image_resize.h"
#include "render/render_context.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "shell/wayland/foreign_toplevels.h"
#include "time/time_format.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <gio/gio.h>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unistd.h>
#include <utility>

namespace {

  constexpr Logger kLog("screenshot");
  constexpr const char* kStateOwner = "screenshot";
  constexpr const char* kLastRegionKey = "last_region";
  constexpr const char* kAnnotateStateOwner = "annotate";
  constexpr const char* kBackdropStateKey = "backdrop";

  std::optional<double> parseDouble(std::string_view text) {
    double value = 0.0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value)) {
      return std::nullopt;
    }
    return value;
  }

  std::uint32_t regionModifierMask(ScreenshotRegionModifier modifier) {
    switch (modifier) {
    case ScreenshotRegionModifier::Super:
      return KeyMod::Super;
    case ScreenshotRegionModifier::Ctrl:
      return KeyMod::Ctrl;
    case ScreenshotRegionModifier::Alt:
      return KeyMod::Alt;
    case ScreenshotRegionModifier::Shift:
      return KeyMod::Shift;
    case ScreenshotRegionModifier::Space:
    case ScreenshotRegionModifier::None:
      return 0;
    }
    return 0;
  }

  std::optional<capture::AnnotationColor> parseAnnotationColor(std::string_view text) {
    std::array<float, 4> channels{};
    std::size_t index = 0;
    std::size_t start = 0;
    while (index < channels.size()) {
      const std::size_t comma = text.find(',', start);
      const std::string_view field = text.substr(start, comma == std::string_view::npos ? comma : comma - start);
      const auto parsed = parseDouble(field);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      channels[index] = std::clamp(static_cast<float>(*parsed), 0.0F, 1.0F);
      ++index;
      if (comma == std::string_view::npos) {
        break;
      }
      start = comma + 1;
    }
    if (index != channels.size()) {
      return std::nullopt;
    }
    return capture::AnnotationColor{
        .r = channels[0],
        .g = channels[1],
        .b = channels[2],
        .a = channels[3],
    };
  }

  std::string encodeRegion(const LogicalRect& region) {
    return std::format("{},{},{},{}", region.x, region.y, region.width, region.height);
  }

  std::optional<LogicalRect> parseRegion(std::string_view text) {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::istringstream input{std::string(text)};
    char firstSeparator = 0;
    char secondSeparator = 0;
    char thirdSeparator = 0;
    if (!(input >> x >> firstSeparator >> y >> secondSeparator >> width >> thirdSeparator >> height)
        || firstSeparator != ','
        || secondSeparator != ','
        || thirdSeparator != ',') {
      return std::nullopt;
    }
    if (width < 2 || height < 2) {
      return std::nullopt;
    }
    return LogicalRect{.x = x, .y = y, .width = width, .height = height};
  }

  // Decoded file pixels stand in for a capture: straight RGBA, no cursor variant.
  [[nodiscard]] std::expected<capture::ScreenshotImage, std::string> loadImageForAnnotation(const std::string& path) {
    auto loaded = loadImageFile(path);
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    if (loaded->width <= 0 || loaded->height <= 0) {
      return std::unexpected("image has no pixels");
    }
    return capture::ScreenshotImage{
        .image = ScreencopyImage{.width = loaded->width, .height = loaded->height, .rgba = std::move(loaded->rgba)},
        .cursorStatus = capture::CursorToggleStatus::NotCaptured,
    };
  }

  capture::FrozenScreenshot*
  findFrozenScreenshot(std::vector<capture::FrozenScreenshot>& screenshots, wl_output* output) {
    for (auto& entry : screenshots) {
      if (entry.output == output) {
        return &entry;
      }
    }
    return nullptr;
  }

  std::vector<wl_output*> validOutputs(const WaylandConnection& wayland) {
    std::vector<wl_output*> outputs;
    for (const auto& output : wayland.outputs()) {
      if (output.output != nullptr && output.logicalWidth > 0 && output.logicalHeight > 0) {
        outputs.push_back(output.output);
      }
    }
    return outputs;
  }

  std::expected<wl_output*, std::string>
  resolveOutputSelector(const WaylandConnection& wayland, std::string_view selector) {
    const std::string token = StringUtils::trim(selector);
    if (token.empty()) {
      return std::unexpected("error: empty monitor selector\n");
    }

    std::vector<wl_output*> matches;
    std::vector<std::string> knownOutputs;
    for (const auto& output : wayland.outputs()) {
      if (output.output == nullptr || output.logicalWidth <= 0 || output.logicalHeight <= 0) {
        continue;
      }
      if (!output.connectorName.empty()) {
        knownOutputs.push_back(output.connectorName);
      }
      if (outputMatchesSelector(token, output)) {
        matches.push_back(output.output);
      }
    }

    std::ranges::sort(knownOutputs);
    knownOutputs.erase(std::ranges::unique(knownOutputs).begin(), knownOutputs.end());
    std::ranges::sort(matches, [](wl_output* a, wl_output* b) {
      return reinterpret_cast<std::uintptr_t>(a) < reinterpret_cast<std::uintptr_t>(b);
    });
    matches.erase(std::ranges::unique(matches).begin(), matches.end());

    if (matches.empty()) {
      std::string error = "error: unknown monitor selector \"" + token + "\"";
      if (!knownOutputs.empty()) {
        error += " (available: " + StringUtils::join(knownOutputs, ", ") + ")";
      }
      error += '\n';
      return std::unexpected(std::move(error));
    }
    if (matches.size() > 1) {
      std::vector<std::string> matchNames;
      matchNames.reserve(matches.size());
      for (wl_output* output : matches) {
        if (const auto* entry = wayland.findOutputByWl(output); entry != nullptr && !entry->connectorName.empty()) {
          matchNames.push_back(entry->connectorName);
        }
      }
      return std::unexpected(
          "error: monitor selector \""
          + token
          + "\" matched multiple outputs: "
          + StringUtils::join(matchNames, ", ")
          + "\n"
      );
    }

    return matches.front();
  }

  NotificationImageData colorDiscImage(const capture::PickedColor& color) {
    constexpr int kSize = 64;
    constexpr float kCenter = static_cast<float>(kSize) * 0.5F;
    constexpr float kRadius = kCenter - 1.0F;
    constexpr float kRingWidth = 2.0F;
    constexpr float kRingMix = 0.35F;

    const std::array<float, 3> fill{
        static_cast<float>(color.r), static_cast<float>(color.g), static_cast<float>(color.b)
    };
    // readableTextColorForBackground is opaque black or white, so its red channel picks the ring's direction.
    const float ringTarget = readableTextColorForBackground(color.color()).r * 255.0F;

    NotificationImageData image{
        .width = kSize,
        .height = kSize,
        .rowStride = kSize * 4,
        .hasAlpha = true,
        .bitsPerSample = 8,
        .channels = 4,
    };
    image.data.resize(static_cast<std::size_t>(kSize) * kSize * 4U);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const float dx = static_cast<float>(x) + 0.5F - kCenter;
        const float dy = static_cast<float>(y) + 0.5F - kCenter;
        const float distance = std::sqrt((dx * dx) + (dy * dy));
        const float coverage = std::clamp(kRadius - distance + 0.5F, 0.0F, 1.0F);
        const float ring = std::clamp(distance - (kRadius - kRingWidth) + 0.5F, 0.0F, 1.0F) * kRingMix;
        auto* out = image.data.data() + ((static_cast<std::size_t>(y) * kSize) + static_cast<std::size_t>(x)) * 4U;
        for (std::size_t c = 0; c < fill.size(); ++c) {
          out[c] = static_cast<std::uint8_t>(std::lround(fill[c] + ((ringTarget - fill[c]) * ring)));
        }
        out[3] = static_cast<std::uint8_t>(std::lround(coverage * 255.0F));
      }
    }
    return image;
  }

  std::string primaryKeybindLabel(const std::vector<KeyChord>& configured, KeybindAction action) {
    if (!configured.empty()) {
      return keyChordDisplayLabel(configured.front());
    }
    const auto defaults = defaultKeybindSet(action);
    return defaults.empty() ? std::string{} : keyChordDisplayLabel(defaults.front());
  }

} // namespace

struct ScreenshotService::CaptureBatch {
  enum class Kind : std::uint8_t { Freeze, Desktop, Region };

  struct Frame {
    wl_output* output = nullptr;
    std::optional<LogicalRect> region;
    std::unique_ptr<ScreenshotCapture> request;
    std::optional<capture::ScreenshotImage> image;
    std::string error;
  };

  void addOutputs(const std::vector<wl_output*>& outputs) {
    frames.reserve(outputs.size());
    for (auto* output : outputs) {
      frames.push_back({.output = output});
    }
  }

  Kind kind;
  capture::ScreenshotOutputOptions options;
  LogicalRect globalRegion{};
  std::vector<Frame> frames;
  std::size_t remaining = 0;
};

ScreenshotService::ScreenshotService(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& configService,
    NotificationManager& notifications, ClipboardService* clipboard
)
    : m_wayland(wayland), m_platform(platform), m_notifications(notifications), m_configService(configService),
      m_clipboard(clipboard), m_capture(wayland), m_toplevelCapture(wayland),
      m_delivery(notifications, configService, clipboard, [this](const std::filesystem::path& path) {
        annotateSavedScreenshot(path);
      }) {}

ScreenshotService::~ScreenshotService() = default;

void ScreenshotService::rememberRegion(const LogicalRect& region) {
  if (region.width < 2 || region.height < 2) {
    return;
  }
  m_configService.setStateString(kStateOwner, kLastRegionKey, encodeRegion(region));
}

std::optional<LogicalRect> ScreenshotService::loadRememberedRegion() const {
  const auto text = m_configService.stateString(kStateOwner, kLastRegionKey);
  if (!text.has_value()) {
    return std::nullopt;
  }
  auto region = parseRegion(*text);
  if (!region.has_value()) {
    return std::nullopt;
  }
  if (capture::intersectGlobalRegion(m_wayland, *region).empty()) {
    return std::nullopt;
  }
  return region;
}

bool ScreenshotService::available() const noexcept { return m_capture.available(); }

void ScreenshotService::onOutputChange() {
  if (m_regionOverlay != nullptr) {
    m_regionOverlay->onOutputChange();
  }
  if (m_annotationOverlay != nullptr) {
    m_annotationOverlay->onOutputChange();
  }
  if (m_colorPickerOverlay != nullptr) {
    m_colorPickerOverlay->onOutputChange();
  }
}

bool ScreenshotService::onPointerEvent(const PointerEvent& event) {
  if (m_annotationOverlay != nullptr && m_annotationOverlay->isActive()) {
    return m_annotationOverlay->onPointerEvent(event);
  }
  if (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive()) {
    return m_colorPickerOverlay->onPointerEvent(event);
  }
  if (m_regionOverlay == nullptr || !m_regionOverlay->isActive()) {
    return false;
  }
  return m_regionOverlay->onPointerEvent(event);
}

bool ScreenshotService::onKeyboardEvent(const KeyboardEvent& event) {
  // While a capture is up, every press is the capture's: a compositor without a focus grab (niri)
  // leaves the keyboard on an older exclusive panel such as the launcher, and a press that fell
  // through from here would land in that panel's search field or launch its selected app (#4641).
  if (m_annotationOverlay != nullptr && m_annotationOverlay->isActive()) {
    return m_annotationOverlay->onKeyboardEvent(event) || event.pressed;
  }
  if (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive()) {
    if (event.pressed) {
      m_colorPickerOverlay->onKeyboardEvent(event);
    }
    return event.pressed;
  }

  const bool regionActive = m_regionOverlay != nullptr && m_regionOverlay->isActive();
  if (!event.pressed) {
    // The region overlay tracks the release of a held Space modifier.
    return regionActive && m_regionOverlay->onKeyRelease(event);
  }
  if (!m_freezeCaptureActive && !regionActive) {
    return false;
  }
  if (regionActive) {
    m_regionOverlay->onKeyboardEvent(event);
    return true;
  }
  if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    cancelRegionCapture();
  }
  return true;
}

void ScreenshotService::onModifiersChanged() {
  if (m_regionOverlay != nullptr && m_regionOverlay->isActive()) {
    m_regionOverlay->onModifiersChanged();
  }
}

bool ScreenshotService::overlayBusy() const noexcept {
  return (m_regionOverlay != nullptr && m_regionOverlay->isActive())
      || (m_annotationOverlay != nullptr && m_annotationOverlay->isActive())
      || (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive())
      || m_nativeCapture.has_value()
      || m_freezeCaptureActive;
}

bool ScreenshotService::captureBusy() const noexcept { return overlayBusy() || m_capture.busy() || m_captureBatch; }

capture::ScreenshotOutputOptions ScreenshotService::outputOptionsFromConfig(const Config& config) {
  const auto& screenshot = config.shell.screenshot;
  capture::ScreenshotOutputOptions options;
  options.saveToFile = screenshot.saveToFile;
  options.copyToClipboard = screenshot.copyToClipboard;
  options.pipeToCommand = screenshot.pipeToCommand;
  options.freezeScreen = screenshot.freezeScreen;
  options.confirmRegion = screenshot.confirmRegion;
  options.rememberLastRegion = screenshot.rememberLastRegion;
  options.showCursor = screenshot.showCursor;
  options.annotate = screenshot.annotate;
  options.skipAnnotateOnCopySave = screenshot.skipAnnotateOnCopySave;
  options.pipeCommand = screenshot.pipeCommand;
  options.directory = screenshot.directory;
  options.filenamePattern = screenshot.filenamePattern;
  options.appendModeSuffix = screenshot.appendModeSuffix;
  options.format = screenshot.format;
  options.quality = screenshot.quality;
  return options;
}

bool ScreenshotService::requestNativeCapture(
    UmbrielScreenshots::Kind kind, const capture::ScreenshotOutputOptions& options, const std::string& connector
) {
  auto& native = m_wayland.extension<UmbrielScreenshots>();
  if ((kind == UmbrielScreenshots::Kind::Region && options.rememberLastRegion)
      || !native.request(kind, connector, options.confirmRegion, options.freezeScreen)) {
    return false;
  }
  m_nativeCapture = options;
  return true;
}

void ScreenshotService::bindNativeScreenshots() {
  // IPC overrides apply to a single request. Only the saved preference
  // should affect later compositor shortcuts.
  auto syncFreezeScreen = [this, alive = std::weak_ptr(m_lifetime)] {
    if (!alive.expired()) {
      m_wayland.extension<UmbrielScreenshots>().setFreezeScreen(m_configService.config().shell.screenshot.freezeScreen);
    }
  };
  syncFreezeScreen();
  m_configService.addReloadCallback(syncFreezeScreen, "screenshot");
  m_wayland.extension<UmbrielScreenshots>().setCompletion([this, alive = std::weak_ptr(m_lifetime)](
                                                              UmbrielScreenshots::Result result,
                                                              UmbrielScreenshots::Kind kind, bool requested,
                                                              UmbrielScreenshots::Frame frame
                                                          ) {
    if (!alive.expired()) {
      finishNativeCapture(result, kind, requested, std::move(frame));
    }
  });
}

std::string
ScreenshotService::captureFullscreenTarget(const std::string& token, const capture::ScreenshotOutputOptions& options) {
  if (token == "all" || token == "*") {
    captureAllOutputs(options);
    return {};
  }
  if (token == "pick") {
    const auto outputs = validOutputs(m_wayland);
    if (outputs.size() <= 1) {
      captureFullscreen(options, outputs.empty() ? nullptr : outputs.front());
      return {};
    }
    auto* renderContext = PanelManager::instance().renderContext();
    if (renderContext == nullptr) {
      return "error: render context unavailable\n";
    }
    beginFullscreenCapture(*renderContext, options);
    return {};
  }
  if (!token.empty()) {
    auto output = resolveOutputSelector(m_wayland, token);
    if (!output) {
      return output.error();
    }
    captureFullscreen(options, *output);
    return {};
  }
  captureFullscreen(options);
  return {};
}

std::string ScreenshotService::captureFocusedWindow(const capture::ScreenshotOutputOptions& options) {
  if (!m_toplevelCapture.available() && !m_wayland.extension<UmbrielScreenshots>().enabled()) {
    return "error: window capture is not available on this compositor\n";
  }
  if (overlayBusy()) {
    return "error: a screenshot overlay is already active\n";
  }
  if (m_toplevelCapture.busy()) {
    return "error: a window capture is already in progress\n";
  }
  if (!options.annotate && !capture::hasAnyOutput(options)) {
    return "error: no screenshot output enabled\n";
  }
  if (requestNativeCapture(UmbrielScreenshots::Kind::Window, options)) {
    rememberAnnotationCaptureTarget();
    return {};
  }
  const auto target = resolveFocusedCaptureTarget();
  if (!target.has_value()) {
    return "error: " + target.error() + "\n";
  }
  rememberAnnotationCaptureTarget();
  captureWindow(*target, options);
  return {};
}

void ScreenshotService::finishNativeCapture(
    UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, bool requested, UmbrielScreenshots::Frame frame
) {
  auto options = requested ? std::exchange(m_nativeCapture, std::nullopt)
                           : std::optional(outputOptionsFromConfig(m_configService.config()));
  if (!options || result == UmbrielScreenshots::Result::Cancelled) {
    return;
  }
  if (result == UmbrielScreenshots::Result::Failed) {
    notifyError("Screenshot failed");
    return;
  }
  if (!requested) {
    if (overlayBusy()) {
      notifyError("A screenshot overlay is already active");
      return;
    }
    rememberAnnotationCaptureTarget();
  }
  if (!options->annotate && !capture::hasAnyOutput(*options)) {
    notifyError("No screenshot output enabled");
    return;
  }
  const char* mode = "screenshot";
  switch (kind) {
  case UmbrielScreenshots::Kind::Output:
    break;
  case UmbrielScreenshots::Kind::Desktop:
    mode = "desktop";
    break;
  case UmbrielScreenshots::Kind::Window:
    mode = "window";
    break;
  case UmbrielScreenshots::Kind::Region:
    mode = "region";
    break;
  }
  playCaptureSound();
  const auto path =
      capture::needsScreenshotPath(*options) ? std::optional(makeScreenshotPath(*options, mode)) : std::nullopt;
  capture::ScreenshotImage image{.image = std::move(frame.image)};
  if (options->showCursor || options->annotate) {
    image = capture::composeCapturedCursor(std::move(image.image), std::move(frame.cursor), options->annotate);
    if (options->showCursor && image.alternative) {
      std::swap(image.image, *image.alternative);
    }
    image.cursorVisible = options->showCursor;
  }
  deliverCaptureResult(std::move(image), *options, path);
}

std::expected<ext_foreign_toplevel_handle_v1*, std::string> ScreenshotService::resolveFocusedCaptureTarget() const {
  auto focusedId = m_platform.focusedCompositorWindowId();
  if (!focusedId.has_value() || focusedId->empty()) {
    focusedId = m_platform.focusedExtToplevelIdentifier();
  }
  if (focusedId.has_value() && !focusedId->empty()) {
    if (auto* handle = m_platform.extHandleForCompositorWindowId(*focusedId); handle != nullptr) {
      return handle;
    }
    if (m_platform.hasExactExtToplevelIdentity()) {
      return std::unexpected("focused window identity is not available yet: " + *focusedId);
    }
  } else if (m_platform.hasExactExtToplevelIdentity()) {
    return std::unexpected("no focused window identity reported by the compositor");
  }

  auto& toplevels = m_wayland.extension<ForeignToplevels>();
  const auto focused = toplevels.activeToplevel();
  if (!focused.has_value() || focused->handle == nullptr) {
    return std::unexpected("no focused window reported by the compositor");
  }
  const std::string appIdLower = StringUtils::toLower(focused->appId);
  const auto appBucketed =
      appIdLower.empty() ? toplevels.extWindowsWithoutAppId() : toplevels.extWindowsForApp(appIdLower, appIdLower);
  const auto siblings = appIdLower.empty() ? toplevels.windowsWithoutAppId(nullptr)
                                           : toplevels.windowsForApp(appIdLower, appIdLower, nullptr);
  std::size_t wlrSameTitleCount = 0;
  for (const auto& sibling : siblings) {
    if (!focused->title.empty() && sibling.title != focused->title) {
      continue;
    }
    ++wlrSameTitleCount;
  }
  const auto match = uniqueExtHandleForTitle(appBucketed, focused->title);
  if (match.matchCount == 0) {
    return std::unexpected("no window matches the focused window: " + focused->title);
  }
  if (match.handle == nullptr || wlrSameTitleCount != match.matchCount) {
    return std::unexpected("multiple windows match the focused window: " + focused->title);
  }
  return match.handle;
}

void ScreenshotService::rememberAnnotationCaptureTarget() {
  m_annotationCaptureTarget = nullptr;
  m_annotationCaptureError.clear();
  if (const auto target = resolveFocusedCaptureTarget(); target.has_value()) {
    m_annotationCaptureTarget = *target;
  } else {
    m_annotationCaptureError = target.error();
  }
}

ext_foreign_toplevel_handle_v1* ScreenshotService::liveAnnotationCaptureTarget() const {
  if (m_annotationCaptureTarget == nullptr) {
    return nullptr;
  }
  bool live = false;
  m_platform.foreignToplevels().visitExtToplevelHandles([&](ext_foreign_toplevel_handle_v1* candidate) {
    live = live || candidate == m_annotationCaptureTarget;
  });
  return live ? m_annotationCaptureTarget : nullptr;
}

void ScreenshotService::captureWindow(
    ext_foreign_toplevel_handle_v1* handle, const capture::ScreenshotOutputOptions& options
) {
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "window")) : std::nullopt;
  m_toplevelCapture.capture(
      handle, 0, 0, [this, options, destPath](std::optional<ScreencopyImage> image, std::string error) {
        if (error.empty() && image.has_value()) {
          playCaptureSound();
          deliverCaptureResult(
              capture::ScreenshotImage{
                  .image = std::move(*image),
                  .cursorVisible = false,
                  .cursorStatus = capture::CursorToggleStatus::NotCaptured,
              },
              options, destPath
          );
          return;
        }
        kLog.warn("window screenshot failed: {}", error);
        notifyError(error.empty() ? "Screenshot failed" : error);
      }
  );
}

wl_output* ScreenshotService::preferredCaptureOutput() const {
  if (wl_output* output = m_platform.preferredInteractiveOutput(); output != nullptr) {
    return output;
  }
  const auto outputs = validOutputs(m_wayland);
  return outputs.empty() ? nullptr : outputs.front();
}

void ScreenshotService::captureFullscreen(const capture::ScreenshotOutputOptions& options, wl_output* output) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (!capture::hasAnyOutput(options)) {
    notifyError("No screenshot output enabled");
    return;
  }
  if (output == nullptr) {
    output = preferredCaptureOutput();
  }
  if (output == nullptr) {
    notifyError("No outputs available");
    return;
  }
  rememberAnnotationCaptureTarget();
  if (const auto* out = m_wayland.findOutputByWl(output); out
      && !out->connectorName.empty()
      && requestNativeCapture(UmbrielScreenshots::Kind::Output, options, out->connectorName)) {
    return;
  }
  playCaptureSound();
  captureOutput(output, std::nullopt, "screenshot", options);
}

void ScreenshotService::captureFullscreenInteractive(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options
) {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (!capture::hasAnyOutput(options)) {
    notifyError("No screenshot output enabled");
    return;
  }
  if (validOutputs(m_wayland).size() <= 1) {
    captureFullscreen(options);
    return;
  }
  beginFullscreenCapture(renderContext, options);
}

void ScreenshotService::beginRegionCapture(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool rememberTarget
) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (!options.annotate && !capture::hasAnyOutput(options)) {
    notifyError("No screenshot output enabled");
    return;
  }

  m_regionOutputOptions = options;
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = false;
  if (rememberTarget) {
    rememberAnnotationCaptureTarget();
  }

  if (requestNativeCapture(UmbrielScreenshots::Kind::Region, options)) {
    return;
  }
  if (options.freezeScreen) {
    scheduleFreezeCapture();
    return;
  }

  startRegionOverlay(renderContext);
}

void ScreenshotService::beginFullscreenCapture(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options
) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (!capture::hasAnyOutput(options)) {
    notifyError("No screenshot output enabled");
    return;
  }

  m_regionOutputOptions = options;
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = true;
  rememberAnnotationCaptureTarget();

  if (options.freezeScreen) {
    scheduleFreezeCapture();
    return;
  }

  startFullscreenOverlay(renderContext);
}

void ScreenshotService::ensureRegionOverlay() {
  if (m_regionRenderContext == nullptr) {
    return;
  }
  if (m_regionOverlay == nullptr) {
    m_regionOverlay = std::make_unique<capture::ScreenshotRegionOverlay>();
  }
  m_regionOverlay->initialize(m_wayland, m_regionRenderContext);
  const auto& keybinds = m_configService.config().keybinds;
  m_regionOverlay->setConfirmKeybindLabels(
      primaryKeybindLabel(keybinds.copy, KeybindAction::Copy), primaryKeybindLabel(keybinds.save, KeybindAction::Save),
      primaryKeybindLabel(keybinds.cancel, KeybindAction::Cancel)
  );
  const auto& screenshotCfg = m_configService.config().shell.screenshot;
  m_regionOverlay->setRegionModifier(
      regionModifierMask(screenshotCfg.regionModifier), screenshotCfg.regionModifier == ScreenshotRegionModifier::Space
  );
  m_regionOverlay->setSelectionBorderWidth(screenshotCfg.regionBorderWidth);
  m_regionOverlay->setDimOpacity(screenshotCfg.regionDimOpacity);
  m_regionOverlay->setShowRegionHint(screenshotCfg.showRegionHint);
  m_regionOverlay->setShowRegionDimensions(screenshotCfg.showRegionDimensions);
  m_regionOverlay->setFailureCallback([this](const std::string& message) {
    m_frozenScreenshots.clear();
    m_regionFullscreenPick = false;
    notifyError(message);
  });

  m_regionOverlay->setCompleteCallback(
      [this](std::optional<LogicalRect> region, wl_output* output, capture::ConfirmAction action) {
        if (!region.has_value()) {
          if (m_regionOverlay != nullptr) {
            if (auto abandoned = m_regionOverlay->takeAbandonedRegion();
                abandoned.has_value() && m_regionOutputOptions.rememberLastRegion) {
              rememberRegion(*abandoned);
            }
            m_regionOverlay->setFrozenScreenshots({});
          }
          m_frozenScreenshots.clear();
          m_regionFullscreenPick = false;
          return;
        }

        if (m_regionFullscreenPick) {
          if (output == nullptr) {
            m_frozenScreenshots.clear();
            if (m_regionOverlay != nullptr) {
              m_regionOverlay->setFrozenScreenshots({});
            }
            m_regionFullscreenPick = false;
            return;
          }
          if (m_regionOutputOptions.freezeScreen && m_regionOverlay != nullptr) {
            m_frozenScreenshots = m_regionOverlay->takeFrozenScreenshots();
          }
          playCaptureSound();
          completeFullscreenSelection(output, m_regionOutputOptions);
          m_regionFullscreenPick = false;
          return;
        }

        if (m_regionOutputOptions.rememberLastRegion) {
          rememberRegion(*region);
        }

        capture::ScreenshotOutputOptions options = m_regionOutputOptions;
        if (action != capture::ConfirmAction::None && options.skipAnnotateOnCopySave) {
          options.annotate = false;
        }
        if (action == capture::ConfirmAction::ForceClipboard) {
          options.copyToClipboard = true;
          options.saveToFile = false;
        } else if (action == capture::ConfirmAction::ForceSave) {
          options.copyToClipboard = false;
          options.saveToFile = true;
        }

        if (options.freezeScreen && m_regionOverlay != nullptr) {
          m_frozenScreenshots = m_regionOverlay->takeFrozenScreenshots();
        }
        playCaptureSound();
        if (options.freezeScreen && !m_frozenScreenshots.empty()) {
          deliverFrozenGlobalRegion(*region, options);
          return;
        }
        captureGlobalRegion(*region, options);
      }
  );
}

void ScreenshotService::startRegionOverlay(RenderContext& renderContext) {
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = false;
  ensureRegionOverlay();
  m_regionOverlay->setFrozenScreenshots({});
  const std::optional<LogicalRect> initial =
      m_regionOutputOptions.rememberLastRegion ? loadRememberedRegion() : std::nullopt;
  m_regionOverlay->begin(false, false, m_regionOutputOptions.confirmRegion, initial);
}

void ScreenshotService::startFullscreenOverlay(RenderContext& renderContext) {
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = true;
  ensureRegionOverlay();
  m_regionOverlay->setFrozenScreenshots({});
  m_regionOverlay->begin(false, true, false);
}

void ScreenshotService::scheduleFreezeCapture() {
  // Marking the freeze active up front makes overlayBusy() reject repeats until it starts.
  m_freezeCaptureActive = true;
  DeferredCall::callLater([this, alive = std::weak_ptr(m_lifetime)] {
    if (!alive.expired() && m_freezeCaptureActive && !m_captureBatch) {
      beginFreezeCapture();
    }
  });
}

void ScreenshotService::beginFreezeCapture() {
  if (m_regionRenderContext == nullptr) {
    m_freezeCaptureActive = false;
    notifyError("Render context unavailable");
    return;
  }

  m_frozenScreenshots.clear();
  CaptureBatch batch{.kind = CaptureBatch::Kind::Freeze, .options = m_regionOutputOptions};
  batch.addOutputs(validOutputs(m_wayland));
  if (batch.frames.empty()) {
    m_freezeCaptureActive = false;
    notifyError("No outputs available");
    return;
  }

  m_freezeCaptureActive = true;
  startCaptureBatch(std::move(batch));
}

void ScreenshotService::startCaptureBatch(CaptureBatch batch) {
  m_captureBatch = std::make_shared<CaptureBatch>(std::move(batch));
  auto& active = *m_captureBatch;
  active.remaining = active.frames.size();
  const bool retainCursor = active.options.annotate
      || (active.kind == CaptureBatch::Kind::Freeze && m_freezeTarget == FreezeTarget::Annotation);

  // Submit every output before waiting for a frame. Keep the original layout order even if replies race.
  for (auto& frame : active.frames) {
    frame.request = std::make_unique<ScreenshotCapture>(m_wayland);
    frame.request->capture(
        frame.output, frame.region, active.options.showCursor, retainCursor,
        [this, &active, &frame](std::optional<capture::ScreenshotImage> image, const std::string& error) {
          frame.image = std::move(image);
          frame.error = error;
          if (--active.remaining == 0) {
            // Leave the last Wayland callback before destroying its capture. Cancellation drops the batch.
            DeferredCall::callLater([this, pending = std::weak_ptr(m_captureBatch)] {
              if (!pending.expired()) {
                finishCaptureBatch();
              }
            });
          }
        }
    );
  }
}

void ScreenshotService::finishCaptureBatch() {
  auto batch = std::move(m_captureBatch);
  if (batch->kind == CaptureBatch::Kind::Freeze) {
    for (auto& frame : batch->frames) {
      if (!frame.image || !frame.error.empty()) {
        kLog.warn("failed to freeze output: {}", frame.error.empty() ? "empty frame" : frame.error);
      } else if (m_wayland.findOutputByWl(frame.output) != nullptr) {
        m_frozenScreenshots.push_back({.output = frame.output, .image = std::move(*frame.image)});
      }
    }
    finishFreezeCapture();
    return;
  }

  const bool region = batch->kind == CaptureBatch::Kind::Region;
  std::vector<capture::GlobalRegionPiece> pieces;
  std::vector<capture::CapturedOutputFrame> frames;
  for (auto& frame : batch->frames) {
    if (!frame.image || !frame.error.empty()) {
      kLog.warn("screenshot failed: {}", frame.error.empty() ? "empty frame" : frame.error);
      notifyError(frame.error.empty() ? "Screenshot failed" : frame.error);
      return;
    }
    const auto* out = m_wayland.findOutputByWl(frame.output);
    if (out == nullptr) {
      notifyError("Failed to combine screenshots");
      return;
    }
    if (region) {
      pieces.push_back({.output = out, .localRegion = *frame.region, .image = std::move(*frame.image)});
    } else {
      frames.push_back({.image = std::move(*frame.image), .output = out});
    }
  }

  auto image = region ? capture::composeGlobalRegion(batch->globalRegion, std::move(pieces))
                      : capture::stitchOutputFrames(std::move(frames));
  if (!image) {
    notifyError("Failed to combine screenshots");
    return;
  }
  const auto& options = batch->options;
  const auto destPath = capture::needsScreenshotPath(options)
      ? std::optional(makeScreenshotPath(options, region ? "region" : "desktop"))
      : std::nullopt;
  deliverCaptureResult(std::move(*image), options, destPath);
}

void ScreenshotService::finishFreezeCapture() {
  m_freezeCaptureActive = false;
  const FreezeTarget target = std::exchange(m_freezeTarget, FreezeTarget::Region);

  if (m_regionRenderContext == nullptr) {
    notifyError("Render context unavailable");
    m_frozenScreenshots.clear();
    return;
  }

  if (target == FreezeTarget::Annotation) {
    if (m_frozenScreenshots.empty()) {
      notifyError("Failed to freeze the screen");
      if (m_annotationOverlay != nullptr && m_annotationOverlay->isActive()) {
        m_annotationOverlay->resumeAfterCapture();
      }
      return;
    }
    ensureAnnotationOverlay();
    m_annotationOverlay->setFrozenScreenshots(std::move(m_frozenScreenshots));
    m_frozenScreenshots.clear();
    if (m_annotationOverlay->isActive()) {
      m_annotationOverlay->resumeAfterCapture();
    } else {
      m_annotationOverlay->begin();
    }
    return;
  }

  if (target == FreezeTarget::ColorPicker) {
    if (m_frozenScreenshots.empty()) {
      notifyError("Failed to freeze screen");
      return;
    }
    ensureColorPickerOverlay();
    m_colorPickerOverlay->begin(std::move(m_frozenScreenshots), preferredCaptureOutput());
    m_frozenScreenshots.clear();
    return;
  }

  if (m_frozenScreenshots.empty()) {
    notifyError("Failed to freeze screen");
    return;
  }

  ensureRegionOverlay();
  m_regionOverlay->setFrozenScreenshots(std::move(m_frozenScreenshots));
  const std::optional<LogicalRect> initial =
      (!m_regionFullscreenPick && m_regionOutputOptions.rememberLastRegion) ? loadRememberedRegion() : std::nullopt;
  m_regionOverlay->begin(
      true, m_regionFullscreenPick, !m_regionFullscreenPick && m_regionOutputOptions.confirmRegion, initial
  );
}

void ScreenshotService::abortFreezeCapture(const std::string& message) {
  m_captureBatch.reset();
  m_freezeCaptureActive = false;
  m_freezeTarget = FreezeTarget::Region;
  m_frozenScreenshots.clear();
  if (!message.empty()) {
    notifyError(message);
  }
}

void ScreenshotService::cancelRegionCapture() {
  if (m_freezeCaptureActive) {
    abortFreezeCapture({});
    return;
  }
  if (m_regionOverlay != nullptr && m_regionOverlay->isActive()) {
    m_regionOverlay->cancelSelection();
  }
}

capture::AnnotationToolState ScreenshotService::loadAnnotationToolState() const {
  capture::AnnotationToolState state = capture::defaultAnnotationToolState();
  if (const auto tool = m_configService.stateString(kAnnotateStateOwner, "tool"); tool.has_value()) {
    if (const auto parsed = capture::annotationToolFromName(*tool); parsed.has_value()) {
      state.tool = *parsed;
    }
  }
  if (const auto fill = m_configService.stateString(kAnnotateStateOwner, "fill"); fill.has_value()) {
    if (const auto parsed = capture::annotationFillModeFromName(*fill); parsed.has_value()) {
      state.fill = *parsed;
    }
  }
  if (const auto encoded = m_configService.stateString(kAnnotateStateOwner, "toolbar_positions"); encoded.has_value()) {
    const nlohmann::json positions = nlohmann::json::parse(*encoded, nullptr, false);
    bool invalid = !positions.is_object();
    if (positions.is_object()) {
      for (const auto& [outputName, position] : positions.items()) {
        if (outputName.empty() || !position.is_object()) {
          invalid = true;
          continue;
        }
        const auto x = position.find("x");
        const auto y = position.find("y");
        if (x == position.end() || y == position.end() || !x->is_number() || !y->is_number()) {
          invalid = true;
          continue;
        }
        const double parsedX = x->get<double>();
        const double parsedY = y->get<double>();
        if (!std::isfinite(parsedX) || !std::isfinite(parsedY)) {
          invalid = true;
          continue;
        }
        state.toolbarPositions.insert_or_assign(outputName, capture::AnnotationPoint{.x = parsedX, .y = parsedY});
      }
    }
    if (invalid) {
      kLog.warn("invalid annotation toolbar position state");
    }
  }
  for (std::size_t i = 0; i < capture::kAnnotationToolCount; ++i) {
    const std::string name(capture::annotationToolName(static_cast<capture::AnnotationTool>(i)));
    if (const auto width = m_configService.stateString(kAnnotateStateOwner, std::format("width_{}", name));
        width.has_value()) {
      if (const auto parsed = parseDouble(*width); parsed.has_value()) {
        state.width[i] = *parsed;
      }
    }
    if (const auto color = m_configService.stateString(kAnnotateStateOwner, std::format("color_{}", name));
        color.has_value()) {
      if (const auto parsed = parseAnnotationColor(*color); parsed.has_value()) {
        state.color[i] = *parsed;
      }
    }
  }
  return state;
}

void ScreenshotService::persistAnnotationToolState(std::string_view key, std::string_view value) {
  m_configService.setStateString(kAnnotateStateOwner, key, value);
}

void ScreenshotService::ensureAnnotationOverlay() {
  if (m_regionRenderContext == nullptr) {
    m_regionRenderContext = PanelManager::instance().renderContext();
  }
  if (m_regionRenderContext == nullptr) {
    return;
  }
  if (m_annotationOverlay == nullptr) {
    m_annotationOverlay = std::make_unique<capture::AnnotationOverlay>();
  }
  m_annotationOverlay->initialize(m_wayland, m_regionRenderContext);
  m_annotationOverlay->setStateSetter([this](std::string_view key, std::string_view value) {
    persistAnnotationToolState(key, value);
  });
  m_annotationOverlay->setFailureCallback([this](const std::string& message) {
    m_pendingDelivery.reset();
    notifyError(message);
  });
  m_annotationOverlay->setClosedCallback([this] {
    m_pendingDelivery.reset();
    endAnnotationSession();
  });
  m_annotationOverlay->setBackdropChangedCallback([this](const capture::ScreenshotBackdropSettings& backdrop) {
    persistScreenshotBackdrop(backdrop);
  });
  m_annotationOverlay->setFeedbackCallback([this](const std::string& message) { notifyError(message); });
  m_annotationOverlay->setFreezeCallback([this] {
    if (m_annotationOverlay == nullptr || !m_annotationOverlay->isActive()) {
      return;
    }
    if (!available()) {
      notifyError("Screen capture is not available on this compositor");
      return;
    }
    // Surfaces go away before the first capture_output request, so the frame the
    // compositor copies no longer contains the ink.
    m_annotationOverlay->hideForCapture();
    m_freezeTarget = FreezeTarget::Annotation;
    beginFreezeCapture();
  });
  m_annotationOverlay->setCaptureRegionCallback([this] {
    if (m_annotationOverlay == nullptr || !m_annotationOverlay->isActive()) {
      return;
    }
    if (!available()) {
      notifyError("Screen capture is not available on this compositor");
      return;
    }
    capture::ScreenshotOutputOptions options =
        m_pendingDelivery.has_value() ? m_pendingDelivery->options : m_regionOutputOptions;
    options.annotate = true;
    if (m_annotationOverlay->mode() != capture::AnnotationMode::Live) {
      options.showCursor = m_annotationOverlay->cursorVisible();
    }
    m_annotationOverlay->cancel();
    // The editor held focus, so keep the target recorded before it opened.
    beginRegionCapture(*m_regionRenderContext, options, false);
  });
  m_annotationOverlay->setCaptureWindowCallback([this] {
    if (m_annotationOverlay == nullptr || !m_annotationOverlay->isActive()) {
      return;
    }
    if (!m_toplevelCapture.available()) {
      notifyError("Window capture is not available on this compositor");
      return;
    }
    if (m_toplevelCapture.busy()) {
      notifyError("A window capture is already in progress");
      return;
    }
    capture::ScreenshotOutputOptions options =
        m_pendingDelivery.has_value() ? m_pendingDelivery->options : m_regionOutputOptions;
    options.annotate = true;
    ext_foreign_toplevel_handle_v1* target = liveAnnotationCaptureTarget();
    if (target == nullptr) {
      notifyError(
          m_annotationCaptureError.empty() ? "The window that was focused when the editor opened is no longer available"
                                           : m_annotationCaptureError
      );
      return;
    }
    m_annotationOverlay->cancel();
    captureWindow(target, options);
  });
  // Done applies the policy captured before the editor opened; Copy and Save apply it too, adding their own
  // output. Without one (frozen annotator) Copy and Save deliver only their own output.
  m_annotationOverlay->setExportCallback([this](ScreencopyImage image, capture::AnnotationExport action) {
    if (m_annotationExportInFlight) {
      return false;
    }
    capture::ScreenshotOutputOptions options;
    std::optional<std::filesystem::path> destPath;
    if (m_pendingDelivery.has_value()) {
      options = m_pendingDelivery->options;
      destPath = m_pendingDelivery->destPath;
    } else if (action == capture::AnnotationExport::Done) {
      return true;
    } else {
      options = m_regionOutputOptions;
      options.saveToFile = false;
      options.copyToClipboard = false;
      options.pipeToCommand = false;
    }
    options.annotate = false;
    options.copyToClipboard = options.copyToClipboard || action == capture::AnnotationExport::Copy;
    options.saveToFile = options.saveToFile || action == capture::AnnotationExport::Save;
    if (options.saveToFile && !destPath.has_value()) {
      destPath = makeScreenshotPath(options, "annotated");
    }
    applyEditorBackdrop(options);
    if (action == capture::AnnotationExport::Done) {
      // The editor closes itself on Done; drop the policy now so a repeated Enter cannot deliver twice.
      m_pendingDelivery.reset();
      m_delivery.deliver(std::move(image), options, destPath);
      return true;
    }
    // Failures keep the editor open so the edit is not lost; until the result is in, further exports are ignored.
    m_annotationExportInFlight = true;
    m_delivery.deliver(
        std::move(image), options, destPath,
        [this, session = m_annotationSession, revision = m_annotationOverlay->contentRevision()](bool delivered) {
          // The editor this export came from may be gone; a newer one must stay untouched.
          if (session != m_annotationSession) {
            return;
          }
          m_annotationExportInFlight = false;
          // Edits made while the export ran keep the editor, and its delivery policy, alive.
          if (delivered && m_annotationOverlay != nullptr && m_annotationOverlay->contentRevision() == revision) {
            m_pendingDelivery.reset();
            m_annotationOverlay->cancel();
          }
        }
    );
    return true;
  });
}

void ScreenshotService::endAnnotationSession() {
  ++m_annotationSession;
  m_annotationExportInFlight = false;
}

void ScreenshotService::beginAnnotation(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool freezeFirst
) {
  if (captureBusy()) {
    return;
  }
  m_regionRenderContext = &renderContext;
  m_regionOutputOptions = options;
  m_regionFullscreenPick = false;
  m_pendingDelivery.reset();
  endAnnotationSession();

  ensureAnnotationOverlay();
  if (m_annotationOverlay == nullptr) {
    notifyError("Render context unavailable");
    return;
  }
  rememberAnnotationCaptureTarget();
  m_annotationOverlay->setToolState(loadAnnotationToolState());
  m_annotationOverlay->setCursorVisible(options.showCursor);

  if (freezeFirst) {
    m_freezeTarget = FreezeTarget::Annotation;
    scheduleFreezeCapture();
    return;
  }

  m_annotationOverlay->setFrozenScreenshots({});
  m_annotationOverlay->begin();
}

void ScreenshotService::beginColorPick(RenderContext& renderContext) {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (captureBusy()) {
    return;
  }
  m_regionRenderContext = &renderContext;
  // Defaults: no cursor in the frozen frames, no annotation cursor retention.
  m_regionOutputOptions = capture::ScreenshotOutputOptions{};
  m_regionFullscreenPick = false;
  m_freezeTarget = FreezeTarget::ColorPicker;
  scheduleFreezeCapture();
}

void ScreenshotService::ensureColorPickerOverlay() {
  if (m_colorPickerOverlay == nullptr) {
    m_colorPickerOverlay = std::make_unique<capture::ColorPickerOverlay>();
  }
  m_colorPickerOverlay->initialize(m_wayland, m_regionRenderContext);
  const auto& keybinds = m_configService.config().keybinds;
  m_colorPickerOverlay->setKeybindLabels({
      .pick = primaryKeybindLabel(keybinds.validate, KeybindAction::Validate),
      .move = std::format(
          "{} {} {} {}", primaryKeybindLabel(keybinds.left, KeybindAction::Left),
          primaryKeybindLabel(keybinds.up, KeybindAction::Up), primaryKeybindLabel(keybinds.down, KeybindAction::Down),
          primaryKeybindLabel(keybinds.right, KeybindAction::Right)
      ),
      .cancel = primaryKeybindLabel(keybinds.cancel, KeybindAction::Cancel),
  });
  m_colorPickerOverlay->setFailureCallback([this](const std::string& message) { notifyError(message); });
  m_colorPickerOverlay->setPickCallback([this](std::optional<capture::PickedColor> color) {
    if (color.has_value()) {
      deliverPickedColor(*color);
    }
  });
}

void ScreenshotService::deliverPickedColor(const capture::PickedColor& color) {
  std::string hex = formatRgbHex(color.color());
  if (m_clipboard == nullptr || !m_clipboard->isAvailable() || !m_clipboard->copyText(hex)) {
    kLog.warn("color pick clipboard copy failed");
    // The body still carries the value so the pick is not lost.
    m_notifications.addInternal(
        "Noctalia", i18n::tr("bar.color-picker.copy-failed"), std::move(hex), Urgency::Critical,
        kDefaultNotificationTimeout, std::nullopt, colorDiscImage(color)
    );
    return;
  }
  m_notifications.addInternal(
      "Noctalia", i18n::tr("bar.color-picker.copied"), std::move(hex), Urgency::Low, kDefaultNotificationTimeout,
      std::nullopt, colorDiscImage(color)
  );
}

std::expected<void, std::string> ScreenshotService::beginImageFileAnnotation(
    RenderContext& renderContext, const std::string& path, const capture::ScreenshotOutputOptions& options
) {
  if (preferredCaptureOutput() == nullptr) {
    return std::unexpected("no usable output for the annotation editor");
  }
  auto image = loadImageForAnnotation(path);
  if (!image) {
    return std::unexpected(image.error());
  }

  m_regionRenderContext = &renderContext;
  m_regionOutputOptions = options;
  m_regionFullscreenPick = false;
  m_frozenScreenshots.clear();

  // Done writes a new screenshot file rather than overwriting the source image.
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "annotated")) : std::nullopt;
  rememberAnnotationCaptureTarget();
  beginImageAnnotation(std::move(*image), options, destPath);
  return {};
}

void ScreenshotService::beginImageAnnotation(
    capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
    std::optional<std::filesystem::path> destPath
) {
  ensureAnnotationOverlay();
  if (m_annotationOverlay == nullptr) {
    kLog.warn("annotate requested but no render context is available; delivering unannotated");
    m_delivery.deliver(std::move(image.image), options, std::move(destPath));
    return;
  }
  m_pendingDelivery = PendingDelivery{.options = options, .destPath = std::move(destPath)};
  endAnnotationSession();
  m_annotationOverlay->setToolState(loadAnnotationToolState());
  m_annotationOverlay->setCursorVisible(options.showCursor);
  m_annotationOverlay->setScreenshotBackdrop(loadScreenshotBackdrop());
  m_annotationOverlay->beginImage(std::move(image), preferredCaptureOutput());
}

void ScreenshotService::deliverFrozenGlobalRegion(
    LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options
) {
  const auto targets = capture::intersectGlobalRegion(m_wayland, globalRegion);
  if (targets.empty()) {
    notifyError("Failed to crop frozen screenshot");
    m_frozenScreenshots.clear();
    return;
  }

  std::vector<capture::GlobalRegionPiece> pieces;
  pieces.reserve(targets.size());
  for (const auto& target : targets) {
    auto* frozen = findFrozenScreenshot(m_frozenScreenshots, target.output);
    const auto* out = m_wayland.findOutputByWl(target.output);
    if (frozen == nullptr || out == nullptr) {
      notifyError("Failed to crop frozen screenshot");
      m_frozenScreenshots.clear();
      return;
    }
    auto cropped = cropScreenshotImage(frozen->image, out->logicalWidth, out->logicalHeight, target.localRegion);
    if (!cropped.has_value()) {
      notifyError("Failed to crop frozen screenshot");
      m_frozenScreenshots.clear();
      return;
    }
    pieces.push_back(
        capture::GlobalRegionPiece{
            .output = out,
            .localRegion = target.localRegion,
            .image = std::move(*cropped),
        }
    );
  }

  m_frozenScreenshots.clear();
  auto composed = capture::composeGlobalRegion(globalRegion, std::move(pieces));
  if (!composed.has_value()) {
    notifyError("Failed to crop frozen screenshot");
    return;
  }

  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "region")) : std::nullopt;
  deliverCaptureResult(std::move(*composed), options, destPath);
}

void ScreenshotService::captureGlobalRegion(LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options) {
  const auto targets = capture::intersectGlobalRegion(m_wayland, globalRegion);
  if (targets.empty()) {
    notifyError("No outputs available");
    return;
  }
  if (targets.size() == 1) {
    captureOutput(targets.front().output, targets.front().localRegion, "region", options);
    return;
  }

  CaptureBatch batch{.kind = CaptureBatch::Kind::Region, .options = options, .globalRegion = globalRegion};
  batch.frames.reserve(targets.size());
  for (const auto& target : targets) {
    batch.frames.push_back({.output = target.output, .region = target.localRegion});
  }
  startCaptureBatch(std::move(batch));
}

void ScreenshotService::deliverFrozenRegion(
    LogicalRect region, wl_output* output, const capture::ScreenshotOutputOptions& options
) {
  auto* frozen = findFrozenScreenshot(m_frozenScreenshots, output);
  const auto* out = m_wayland.findOutputByWl(output);
  if (frozen == nullptr || out == nullptr) {
    notifyError("Failed to crop frozen screenshot");
    m_frozenScreenshots.clear();
    return;
  }

  auto cropped = cropScreenshotImage(frozen->image, out->logicalWidth, out->logicalHeight, region);
  m_frozenScreenshots.clear();
  if (!cropped.has_value()) {
    notifyError("Failed to crop frozen screenshot");
    return;
  }

  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "region")) : std::nullopt;
  deliverCaptureResult(std::move(*cropped), options, destPath);
}

void ScreenshotService::completeFullscreenSelection(
    wl_output* output, const capture::ScreenshotOutputOptions& options
) {
  if (output == nullptr) {
    m_frozenScreenshots.clear();
    return;
  }
  if (options.freezeScreen && !m_frozenScreenshots.empty()) {
    const auto* out = m_wayland.findOutputByWl(output);
    if (out == nullptr) {
      notifyError("Failed to crop frozen screenshot");
      m_frozenScreenshots.clear();
      return;
    }
    deliverFrozenRegion(
        LogicalRect{
            .x = 0,
            .y = 0,
            .width = out->logicalWidth,
            .height = out->logicalHeight,
        },
        output, options
    );
    return;
  }
  m_frozenScreenshots.clear();
  captureOutput(output, std::nullopt, "screenshot", options);
}

void ScreenshotService::captureOutput(
    wl_output* output, std::optional<LogicalRect> region, const std::string& labelBase,
    const capture::ScreenshotOutputOptions& options, int pathSuffix
) {
  if (output == nullptr) {
    notifyError("No output for capture");
    return;
  }

  PendingCapture pending{
      .output = output,
      .region = region,
      .outputOptions = options,
      .labelBase = labelBase,
      .pathSuffix = pathSuffix,
  };
  if (m_capture.busy()) {
    m_captureQueue.push_back(std::move(pending));
    return;
  }
  startCapture(pending);
}

void ScreenshotService::startCapture(const PendingCapture& pending) {
  auto destPath = capture::needsScreenshotPath(pending.outputOptions)
      ? std::optional(makeScreenshotPath(pending.outputOptions, pending.labelBase, pending.pathSuffix))
      : std::nullopt;
  m_capture.capture(
      pending.output, pending.region, pending.outputOptions.showCursor, pending.outputOptions.annotate,
      [this, options = pending.outputOptions,
       destPath = std::move(destPath)](std::optional<capture::ScreenshotImage> image, const std::string& error) {
        onCaptureComplete(std::move(image), error, options, destPath);
      }
  );
}

void ScreenshotService::startNextQueuedCapture() {
  if (m_captureQueue.empty() || m_capture.busy()) {
    return;
  }
  DeferredCall::callLater([this] {
    if (m_captureQueue.empty() || m_capture.busy()) {
      return;
    }
    PendingCapture pending = std::move(m_captureQueue.front());
    m_captureQueue.erase(m_captureQueue.begin());
    startCapture(pending);
  });
}

void ScreenshotService::captureAllOutputs(const capture::ScreenshotOutputOptions& options) {
  if (captureBusy()) {
    return;
  }
  rememberAnnotationCaptureTarget();
  if (requestNativeCapture(UmbrielScreenshots::Kind::Desktop, options)) {
    return;
  }
  const auto outputs = validOutputs(m_wayland);
  if (outputs.empty()) {
    notifyError("No outputs available");
    return;
  }
  playCaptureSound();
  if (outputs.size() == 1) {
    const auto* out = m_wayland.findOutputByWl(outputs.front());
    if (out == nullptr) {
      notifyError("No outputs available");
      return;
    }
    captureOutput(
        outputs.front(), std::nullopt, out->connectorName.empty() ? "monitor-1" : out->connectorName, options
    );
    return;
  }

  CaptureBatch batch{.kind = CaptureBatch::Kind::Desktop, .options = options};
  batch.addOutputs(outputs);
  startCaptureBatch(std::move(batch));
}

void ScreenshotService::deliverCaptureResult(
    capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
    std::optional<std::filesystem::path> destPath
) {
  if (options.annotate && image.image.width > 0 && image.image.height > 0) {
    beginImageAnnotation(std::move(image), options, std::move(destPath));
    return;
  }
  m_delivery.deliver(std::move(image.image), options, std::move(destPath));
}

// The backdrop comes only from the Image-mode editor, which previews and edits it.
void ScreenshotService::applyEditorBackdrop(capture::ScreenshotOutputOptions& options) const {
  if (m_annotationOverlay != nullptr && m_annotationOverlay->mode() == capture::AnnotationMode::Image) {
    options.backdrop = capture::resolveScreenshotBackdrop(m_annotationOverlay->screenshotBackdrop());
  }
}

// The editor's backdrop lives in the annotate state, next to its tool preferences.
void ScreenshotService::persistScreenshotBackdrop(const capture::ScreenshotBackdropSettings& backdrop) {
  const nlohmann::json json = {
      {"enabled", backdrop.enabled},
      {"gradient", backdrop.gradient},
      {"gradient_start", colorSpecToConfigString(backdrop.gradientStart)},
      {"gradient_end", colorSpecToConfigString(backdrop.gradientEnd)},
      {"gradient_angle", backdrop.gradientAngle},
      {"padding", backdrop.padding},
      {"corner_radius", backdrop.cornerRadius},
      {"shadow", backdrop.shadow},
      {"shadow_color", colorSpecToConfigString(backdrop.shadowColor)},
      {"shadow_opacity", backdrop.shadowOpacity},
      {"shadow_blur", backdrop.shadowBlur},
      {"shadow_offset_x", backdrop.shadowOffsetX},
      {"shadow_offset_y", backdrop.shadowOffsetY},
  };
  persistAnnotationToolState(kBackdropStateKey, json.dump());
}

capture::ScreenshotBackdropSettings ScreenshotService::loadScreenshotBackdrop() const {
  capture::ScreenshotBackdropSettings backdrop;
  const auto text = m_configService.stateString(kAnnotateStateOwner, kBackdropStateKey);
  if (!text.has_value()) {
    return backdrop;
  }
  const nlohmann::json json = nlohmann::json::parse(*text, nullptr, false);
  if (!json.is_object()) {
    return backdrop;
  }
  const auto read = [&json](const char* key, auto& out) {
    if (const auto it = json.find(key); it != json.end()) {
      try {
        out = it->get<std::remove_reference_t<decltype(out)>>();
      } catch (const nlohmann::json::exception&) {
      }
    }
  };
  const auto readColor = [&json](const char* key, ColorSpec& out) {
    if (const auto it = json.find(key); it != json.end() && it->is_string()) {
      try {
        out = colorSpecFromConfigString(it->get<std::string>());
      } catch (const std::exception&) {
      }
    }
  };
  read("enabled", backdrop.enabled);
  read("gradient", backdrop.gradient);
  readColor("gradient_start", backdrop.gradientStart);
  readColor("gradient_end", backdrop.gradientEnd);
  read("gradient_angle", backdrop.gradientAngle);
  read("padding", backdrop.padding);
  read("corner_radius", backdrop.cornerRadius);
  read("shadow", backdrop.shadow);
  readColor("shadow_color", backdrop.shadowColor);
  read("shadow_opacity", backdrop.shadowOpacity);
  read("shadow_blur", backdrop.shadowBlur);
  read("shadow_offset_x", backdrop.shadowOffsetX);
  read("shadow_offset_y", backdrop.shadowOffsetY);
  return backdrop;
}

// One capture on its way out: the worker fills size and PNG, the main thread records the clipboard result.
void ScreenshotService::onCaptureComplete(
    std::optional<capture::ScreenshotImage> image, const std::string& error,
    const capture::ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath
) {
  if (!error.empty() || !image.has_value()) {
    kLog.warn("screenshot failed: {}", error.empty() ? "empty frame" : error);
    notifyError(error.empty() ? "Screenshot failed" : error);
    startNextQueuedCapture();
    return;
  }

  deliverCaptureResult(std::move(*image), options, std::move(destPath));
  startNextQueuedCapture();
}

std::filesystem::path ScreenshotService::makeScreenshotPath(
    const capture::ScreenshotOutputOptions& options, const std::string& labelBase, int suffix
) const {
  // An open editor still holds the name its Done or Save will write to.
  return m_delivery.makePath(
      options, labelBase, suffix, m_pendingDelivery.has_value() ? m_pendingDelivery->destPath : std::nullopt
  );
}

void ScreenshotService::annotateSavedScreenshot(const std::filesystem::path& path) {
  if (overlayBusy()) {
    notifyError("A screenshot overlay is already active");
    return;
  }
  auto* renderContext = PanelManager::instance().renderContext();
  if (renderContext == nullptr) {
    notifyError("Render context unavailable");
    return;
  }
  if (const auto started =
          beginImageFileAnnotation(*renderContext, path.string(), outputOptionsFromConfig(m_configService.config()));
      !started) {
    notifyError(started.error());
  }
}

void ScreenshotService::notifyError(const std::string& message) { m_delivery.notifyError(message); }

void ScreenshotService::setSoundPlayer(SoundPlayer* soundPlayer) { m_soundPlayer = soundPlayer; }

void ScreenshotService::playCaptureSound() {
  if (m_soundPlayer != nullptr) {
    m_soundPlayer->play(SoundPlayer::kEventScreenCapture);
  }
}
