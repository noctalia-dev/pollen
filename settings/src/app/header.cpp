#include "app/header.h"

#include "app/navigation.h"
#include "app/window.h"
#include "features/pages/preview.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/ui_parts.h"
#include "wayland/toplevel_surface.h"

#include <algorithm>
#include <cmath>

namespace pollen {
  using namespace parts;
  using parts::text;

  Header::Header(HeaderHost host) : m_host(std::move(host)) {}

  void Header::detach() {
    m_search = nullptr;
    m_backButton = nullptr;
    m_minimize = m_maximize = m_close = nullptr;
    m_logo = nullptr;
  }

  void Header::setCanGoBack(bool enabled) { m_backButton->setEnabled(enabled); }

  void Header::clearSearch() {
    if (m_search) {
      m_search->setValue("");
    }
  }

  void Header::sync(Renderer& renderer, float bufferScale) {
    // Floating or tiling the window can change its controls without resizing it.
    const bool client = !m_host.surface.serverDecorated();
    m_minimize->setVisible(client && m_host.surface.canMinimize());
    m_maximize->setVisible(client && m_host.surface.canMaximize());
    m_close->setVisible(client);
    if (m_logoDirty) {
      const auto size = static_cast<int>(std::lround(m_logo->width() * bufferScale));
      setIllustration(renderer, *m_logo, "pollen-mark.svg", size);
      m_logoDirty = false;
    }
  }

  std::unique_ptr<Node> Header::build(Renderer& renderer, float w, float rail) {
    auto header = ui::node({.width = w, .height = kHeight});
    m_logo = place(*header, ui::image({.width = 34, .height = 34}), 18, 16);
    m_logoDirty = true;
    auto title =
        text(i18n::tr("settings.window.title"), Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold);
    auto arrows = row(Style::spaceXs);
    auto prev = button("", "chevron-left", m_host.back);
    m_backButton = prev.get();
    auto next = button("", "chevron-right", m_host.forward);
    next->setEnabled(m_host.navigation.canGoForward());
    prev->setTooltip(i18n::tr("settings.window.back"));
    next->setTooltip(i18n::tr("settings.window.forward"));
    prev->setSize(36, 38);
    next->setSize(36, 38);
    arrows->addChild(std::move(prev));
    arrows->addChild(std::move(next));
    // Reserve equal space on both sides so search stays centered as the sidebar changes width.
    const float titleX = m_logo->x() + m_logo->width() + Style::spaceSm;
    const float arrowWidth = arrows->measure(renderer, LayoutConstraints{}).width;
    const float leftControls = titleX + arrowWidth + 2 * Style::spaceMd;
    constexpr float minSearchWidth = 240.F;
    title->setMaxWidth((w - minSearchWidth) * .5F - leftControls);
    title->setEllipsize(TextEllipsize::End);
    title->measure(renderer);
    constexpr float actionWidth = Style::controlHeight + 3 * (Style::spaceXs + Style::controlHeightSm);
    const float side = std::max(leftControls + title->width(), actionWidth + 2 * Style::spaceMd);
    const float titleY = (kHeight - title->height()) * .5F;
    place(*header, std::move(title), titleX, titleY);
    addWindowDragArea(*header, m_host.surface, kHeight);
    const float searchW = std::min(460.F, w - 2 * side);
    const float searchX = (w - searchW) * .5F;
    const float arrowsX = std::min(rail + Style::spaceSm, searchX - arrowWidth - Style::spaceMd);
    constexpr float controlY = (kHeight - Style::controlHeight) * .5F;
    place(*header, std::move(arrows), arrowsX, controlY);

    auto searchFrame = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceMd,
        .paddingH = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::Surface),
        .styleRadius = Style::radiusLg,
        .width = searchW,
        .height = Style::controlHeight,
    });
    searchFrame->addChild(icon("search", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
    auto input = ui::input({
        .out = &m_search,
        .value = m_host.navigation.query(),
        .placeholder = i18n::tr("settings.window.search-placeholder"),
        .font = TextFont{.size = Style::fontSizeBody},
        .controlHeight = Style::controlHeight,
        .horizontalPadding = 0,
        .clearButtonEnabled = true,
        .frameVisible = false,
        .flexGrow = 1,
        .onSubmit = m_host.submitSearch,
        .configure = [frame = searchFrame.get()](Input& field) {
          field.setSubmitOnEnter(true);
          field.inputArea()->setTabFocusKey("search");
          field.setOnFocusGain([frame] { frame->setBorder(focusRingColorSpec(), Style::focusRingWidth); });
          field.setOnFocusLoss([frame] { frame->clearBorder(); });
        },
    });
    searchFrame->addChild(std::move(input));
    Flex* keybind = nullptr;
    if (searchW >= 315) {
      searchFrame->addChild(
          ui::row(
              {.out = &keybind,
               .paddingV = Style::spaceXs,
               .paddingH = Style::spaceSm,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
               .styleRadius = Style::radiusMd,
               .visible = m_host.navigation.query().empty()},
              text("Ctrl + F", Style::fontSizeMini, ColorRole::OnSurfaceVariant)
          )
      );
    }
    m_search->setOnChange([this, keybind](const std::string& value) {
      if (keybind) {
        keybind->setVisible(value.empty());
      }
      m_host.search(value);
    });
    place(*header, std::move(searchFrame), searchX, controlY);
    const bool light = isResolvedLightTheme();
    auto mode = button("", light ? "moon" : "sun", [this, light] { m_host.chooseTheme(!light); });
    mode->setEnabled(m_host.canChooseTheme());
    mode->setTooltip(light ? i18n::tr("settings.window.dark-mode") : i18n::tr("settings.window.light-mode"));
    auto actions = ui::row(
        {.align = FlexAlign::Center,
         .justify = FlexJustify::End,
         .gap = Style::spaceXs,
         .width = actionWidth,
         .height = kHeight},
        std::move(mode)
    );
    const auto addControl = [&](const char* glyph, const char* tooltip, std::function<void()> run) {
      auto control = button("", glyph, std::move(run), ButtonVariant::Ghost, Style::controlHeightSm);
      control->setTooltip(i18n::tr(tooltip));
      auto* result = control.get();
      actions->addChild(std::move(control));
      return result;
    };
    m_minimize = addControl("minus", "settings.window.minimize", [this] { m_host.surface.minimize(); });
    m_maximize = addControl("square", "settings.window.maximize", [this] { m_host.surface.toggleMaximized(); });
    m_close = addControl("x", "common.close", [this] { m_host.surface.close(); });
    place(*header, std::move(actions), w - actionWidth - Style::spaceMd, 0);
    return header;
  }
} // namespace pollen
