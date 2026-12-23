#include "app/header.h"

#include "app/navigation.h"
#include "features/pages/preview.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/ui_parts.h"
#include "wayland/toplevel_surface.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace pollen {
  using namespace parts;
  using parts::text;

  Header::Header(HeaderHost host) : m_host(std::move(host)) {}

  void Header::detach() {
    m_search = nullptr;
    m_backButton = nullptr;
    m_logo = nullptr;
  }

  void Header::setCanGoBack(bool enabled) { m_backButton->setEnabled(enabled); }

  void Header::clearSearch() {
    if (m_search) {
      m_search->setValue("");
    }
  }

  void Header::syncLogo(Renderer& renderer, float bufferScale) {
    if (m_logoDirty) {
      const auto size = static_cast<int>(std::lround(m_logo->width() * bufferScale));
      setIllustration(renderer, *m_logo, "pollen-mark.svg", size);
      m_logoDirty = false;
    }
  }

  std::unique_ptr<Node> Header::build(Renderer& renderer, float w, float rail, bool serverDecorated) {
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
    const float modeX = w - (serverDecorated ? 54 : 165);
    const float side = std::max(leftControls + title->width(), w - modeX + Style::spaceMd);
    const float titleY = (kHeight - title->height()) * .5F;
    place(*header, std::move(title), titleX, titleY);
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
    place(*header, std::move(mode), modeX, controlY);

    if (!serverDecorated) {
      auto minimize = button("", "minus", [this] { m_host.surface.minimize(); });
      auto maximize = button("", "square", [this] { m_host.surface.toggleMaximized(); });
      auto close = button("", "x", [this] { m_host.surface.close(); });
      minimize->setTooltip(i18n::tr("settings.window.minimize"));
      maximize->setTooltip(i18n::tr("settings.window.maximize"));
      close->setTooltip(i18n::tr("common.close"));
      for (auto* b : {minimize.get(), maximize.get(), close.get()}) {
        b->setControlHeight(Style::controlHeightSm);
        b->setSize(Style::controlHeightSm, Style::controlHeightSm);
      }
      place(*header, std::move(minimize), w - 116, 17);
      place(*header, std::move(maximize), w - 80, 17);
      place(*header, std::move(close), w - 44, 17);
      // A free area of the header doubles as the client-side title bar.
      auto drag = std::make_unique<InputArea>();
      drag->setSize(std::min(rail, arrowsX), kHeight);
      drag->setOnPress([this](const InputArea::PointerData& press) {
        if (press.pressed && press.button == BTN_LEFT) {
          m_host.surface.beginMove(press.serial);
        }
      });
      place(*header, std::move(drag), 0, 0);
    }
    return header;
  }
} // namespace pollen
