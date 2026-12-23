#include "shell/osd/display_labels.h"

#include "core/ui_phase.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/request.h"
#include "render/render_context.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <string_view>

namespace {
  auto displayCard(std::size_t number, const std::string& connector) {
    return ui::column(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::Center,
            .paddingH = Style::spaceMd,
            .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
            .styleRadius = Style::radiusXl,
            .border = colorSpecFromRole(ColorRole::OutlineVariant),
        },
        ui::label({
            .text = std::to_string(number),
            .font = {.size = 3 * Style::fontSizeHeader, .weight = FontWeight::Bold},
            .color = colorSpecFromRole(ColorRole::Primary),
        }),
        ui::label({
            .text = connector,
            .font = {.size = Style::fontSizeTitle, .weight = FontWeight::SemiBold},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxLines = 1,
            .textAlign = TextAlign::Center,
            .ellipsize = TextEllipsize::End,
        })
    );
  }

  std::unique_ptr<LayerSurface> displaySurface(WaylandConnection& wayland, RenderContext& render, Flex& card) {
    const float scale = std::max(1.F, render.textScale());
    const auto width = static_cast<std::uint32_t>(std::lround(176 * scale));
    const auto height = static_cast<std::uint32_t>(std::lround(128 * scale));
    auto surface = std::make_unique<LayerSurface>(
        wayland,
        LayerSurfaceConfig{
            .nameSpace = "pollen-display-label",
            .layer = LayerShellLayer::Overlay,
            .anchor = LayerShellAnchor::Top,
            .width = width,
            .height = height,
            .marginTop = static_cast<std::int32_t>(Style::spaceLg),
            .defaultWidth = width,
            .defaultHeight = height,
        }
    );
    surface->setRenderContext(&render);
    surface->setClickThrough(true);
    surface->setSceneRoot(&card);
    surface->setConfigureCallback([target = surface.get()](auto, auto) { target->requestLayout(); });
    surface->setPrepareFrameCallback([target = surface.get(), &card, &render](bool, bool) {
      render.makeCurrent(target->renderTarget());
      UiPhaseScope phase(UiPhase::Layout);
      card.setSize(static_cast<float>(target->width()), static_cast<float>(target->height()));
      card.layout(target->renderTarget().renderer());
    });
    return surface;
  }
} // namespace

void DisplayLabels::registerIpc(IpcService& ipc, WaylandConnection& wayland, RenderContext& render) {
  namespace wire = pollen::desktop::ipc;
  ipc.bindRequest(
      wire::cmd::identifyDisplays, [this, &wayland, &render](const nlohmann::json& request) -> IpcService::Result {
        const auto names = request.find(wire::displayConnectors);
        if (names == request.end() || !names->is_array() || names->empty()) {
          return std::unexpected("expected an ordered list of display connectors");
        }
        std::map<std::string_view, std::size_t> numbers;
        for (const auto& name : *names) {
          const auto* value = name.get_ptr<const std::string*>();
          if (!value
              || value->empty()
              || value->contains('\0')
              || !numbers.emplace(*value, numbers.size() + 1).second) {
            return std::unexpected("invalid or duplicate display connector");
          }
        }

        std::vector<Badge> badges;
        for (const auto& output : wayland.outputs()) {
          if (!output.done || !output.output || !output.hasUsableGeometry()) {
            continue;
          }
          const auto it = numbers.find(output.connectorName);
          if (it == numbers.end()) {
            return std::unexpected("connected displays changed");
          }
          auto card = displayCard(it->second, output.connectorName);
          auto surface = displaySurface(wayland, render, *card);
          if (!surface->initialize(output.output)) {
            return std::unexpected("failed to create display label on " + output.connectorName);
          }
          badges.push_back({std::move(card), std::move(surface)});
        }
        if (badges.empty()) {
          return std::unexpected("no active displays");
        }
        m_badges = std::move(badges);
        m_timeout.start(std::chrono::seconds(3), [this] { m_badges.clear(); });
        return true;
      }
  );
}

void DisplayLabels::hide() {
  m_timeout.stop();
  m_badges.clear();
}
