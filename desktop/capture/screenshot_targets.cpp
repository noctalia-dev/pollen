#include "capture/screenshot_targets.h"

#include "config/config_types.h"
#include "shell/wayland/ext_foreign_toplevels.h"
#include "shell/wayland/foreign_toplevels.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <format>

namespace capture {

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

  std::expected<ext_foreign_toplevel_handle_v1*, std::string>
  resolveFocusedWindow(CompositorPlatform& platform, WaylandConnection& wayland) {
    auto focusedId = platform.focusedCompositorWindowId();
    if (!focusedId.has_value() || focusedId->empty()) {
      focusedId = platform.focusedExtToplevelIdentifier();
    }
    if (focusedId.has_value() && !focusedId->empty()) {
      if (auto* handle = platform.extHandleForCompositorWindowId(*focusedId); handle != nullptr) {
        return handle;
      }
      if (platform.hasExactExtToplevelIdentity()) {
        return std::unexpected("focused window identity is not available yet: " + *focusedId);
      }
    } else if (platform.hasExactExtToplevelIdentity()) {
      return std::unexpected("no focused window identity reported by the compositor");
    }

    auto& toplevels = wayland.extension<ForeignToplevels>();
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

  wl_output* outputAtGlobalPoint(const WaylandConnection& wayland, double globalX, double globalY) {
    for (const auto& out : wayland.outputs()) {
      if (out.output == nullptr || out.logicalWidth <= 0 || out.logicalHeight <= 0) {
        continue;
      }
      if (globalX >= static_cast<double>(out.logicalX)
          && globalX < static_cast<double>(out.logicalX + out.logicalWidth)
          && globalY >= static_cast<double>(out.logicalY)
          && globalY < static_cast<double>(out.logicalY + out.logicalHeight)) {
        return out.output;
      }
    }
    return nullptr;
  }

  std::optional<LogicalRect> globalDesktopBounds(const WaylandConnection& wayland) {
    bool any = false;
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    for (const auto& out : wayland.outputs()) {
      if (out.output == nullptr || out.logicalWidth <= 0 || out.logicalHeight <= 0) {
        continue;
      }
      const int x0 = out.logicalX;
      const int y0 = out.logicalY;
      const int x1 = out.logicalX + out.logicalWidth;
      const int y1 = out.logicalY + out.logicalHeight;
      if (!any) {
        minX = x0;
        minY = y0;
        maxX = x1;
        maxY = y1;
        any = true;
        continue;
      }
      minX = std::min(minX, x0);
      minY = std::min(minY, y0);
      maxX = std::max(maxX, x1);
      maxY = std::max(maxY, y1);
    }
    if (!any) {
      return std::nullopt;
    }
    return LogicalRect{.x = minX, .y = minY, .width = maxX - minX, .height = maxY - minY};
  }

  void RememberedWindow::remember(CompositorPlatform& platform, WaylandConnection& wayland) {
    m_window = nullptr;
    m_error.clear();
    if (const auto target = resolveFocusedWindow(platform, wayland); target.has_value()) {
      m_window = *target;
    } else {
      m_error = target.error();
    }
  }

  ext_foreign_toplevel_handle_v1* RememberedWindow::live(CompositorPlatform& platform) const {
    if (m_window == nullptr) {
      return nullptr;
    }
    bool live = false;
    platform.foreignToplevels().visitExtToplevelHandles([&](ext_foreign_toplevel_handle_v1* candidate) {
      live = live || candidate == m_window;
    });
    return live ? m_window : nullptr;
  }

  std::string RememberedWindow::unavailableReason() const {
    return m_error.empty() ? "The window that was focused when the editor opened is no longer available" : m_error;
  }

} // namespace capture
