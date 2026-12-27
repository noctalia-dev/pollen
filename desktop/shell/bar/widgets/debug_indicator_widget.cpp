#ifndef NDEBUG

#include "shell/bar/widgets/debug_indicator_widget.h"

#include "app/build_info.h"
#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <utility>

void DebugIndicatorWidget::create() {
  auto container = ui::inputArea(
      {.acceptedButtons = 0},
      ui::glyph({
          .out = &m_glyph,
          .glyph = "code",
          .glyphSize = Style::baseGlyphSize * m_contentScale,
          .color = widgetIconColorOr(colorSpecFromRole(ColorRole::Primary)),
      })
  );
  container->setTooltip(i18n::tr("bar.widgets.debug", "version", pollen::desktop::build_info::displayVersion()));
  setRoot(std::move(container));
}

void DebugIndicatorWidget::doLayout(Renderer& renderer, float, float) {
  m_glyph->setGlyphSize(Style::baseGlyphSize * m_contentScale);
  m_glyph->measure(renderer);
  root()->setSize(m_glyph->width(), m_glyph->height());
}

#endif
