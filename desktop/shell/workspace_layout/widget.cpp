#include "shell/workspace_layout/widget.h"

#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "shell/workspace_layout/layout.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/desktop_state.h"

const pollen::desktop::bar::WidgetDefinition<WorkspaceLayoutWidget::Options>& workspaceLayoutWidgetDefinition() {
  using pollen::desktop::bar::field;
  using Options = WorkspaceLayoutWidget::Options;
  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
      .type = "workspace_layout",
      .fields = {
          field<&Options::showLayoutName>({.key = "show_layout_name"}),
          field<&Options::showWorkspaceName>({.key = "show_workspace_name"}),
      },
  };
  return definition;
}

void WorkspaceLayoutWidget::create() {
  auto area = ui::inputArea({});
  area->addChild(ui::glyph({.out = &m_glyph, .glyphSize = Style::baseGlyphSize * m_contentScale}));
  area->addChild(
      ui::label(
          {.out = &m_label,
           .font = labelFont().sized(Style::fontSizeBody * fontScale()),
           .maxWidth = 180.0F * m_contentScale,
           .ellipsize = TextEllipsize::End}
      )
  );
  setRoot(std::move(area));
}

void WorkspaceLayoutWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  m_vertical = containerHeight > containerWidth;
  doUpdate(renderer);
  if (root()->visible()) {
    layoutGlyphValue(
        {.glyph = m_glyph, .value = m_label, .vertical = m_vertical, .horizontalGap = Style::spaceXs * m_contentScale}
    );
  }
}

void WorkspaceLayoutWidget::doUpdate(Renderer& renderer) {
  const auto* workspace = m_platform.focusedWorkspace();
  auto* area = static_cast<InputArea*>(root());
  if (!workspace || !workspace->layout) {
    area->setVisible(false);
    area->setSize(0.0F, 0.0F);
    return;
  }
  area->setVisible(true);
  const auto submap = m_platform.submap();
  const auto layout = *workspace->layout;
  const auto name = workspace_layout::label(layout);
  const auto color = colorSpecFromRole(submap.empty() ? ColorRole::OnSurface : ColorRole::Primary);
  m_glyph->setGlyph(submap.empty() ? workspace_layout::glyph(layout) : "keyboard");
  m_glyph->setColor(widgetIconColorOr(color));
  m_glyph->measure(renderer);

  std::string text;
  if (!submap.empty()) {
    text = submap;
  } else if (m_options.showLayoutName) {
    text = name;
  }
  if (m_options.showWorkspaceName) {
    if (!text.empty()) {
      text += " · ";
    }
    text += workspace->name;
  }
  m_label->setVisible(!m_vertical && !text.empty());
  if (m_label->visible()) {
    m_label->setText(text);
    m_label->setColor(widgetForegroundOr(color));
    m_label->measure(renderer);
  }
  auto tooltip = workspace->name + " · " + name;
  if (!submap.empty()) {
    tooltip += " · " + std::string(submap);
  }
  area->setTooltip(tooltip);
}
