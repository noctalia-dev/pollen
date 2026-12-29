#include "shell/workspace_layout/panel.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "shell/panel/panel_manager.h"
#include "shell/workspace_layout/layout.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "umbriel/desktop_state.h"

#include <format>

namespace {
  using umbriel::Layout;
  using umbriel::LayoutAction;
  using umbriel::WorkspaceMove;

  constexpr float kSplitWidth = 520.0F;
  constexpr float kWideHeight = 352.0F;

  std::unique_ptr<Button>
  iconButton(Button** out, std::string glyph, std::string tooltip, float scale, std::function<void()> click) {
    return ui::button({
        .out = out,
        .glyph = std::move(glyph),
        .glyphSize = Style::baseGlyphSize * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .tooltip = std::move(tooltip),
        .minWidth = Style::controlHeightSm * scale,
        .padding = Style::spaceXs * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .onClick = std::move(click),
    });
  }
} // namespace

float WorkspaceLayoutPanel::preferredWidth() const { return scaled(636.0F); }
float WorkspaceLayoutPanel::preferredHeight() const { return scaled(548.0F); }

PanelPlacement WorkspaceLayoutPanel::panelPlacement() const noexcept {
  return m_config.config().shell.panel.workspaceLayoutPlacement;
}

void WorkspaceLayoutPanel::create() {
  m_rows.clear();
  const float gap = scaled(Style::spaceSm);
  const TextFont heading{.size = scaled(Style::fontSizeBody), .weight = FontWeight::SemiBold};
  auto rootLayout = ui::row({.out = &m_rootLayout, .align = FlexAlign::Stretch, .gap = scaled(Style::panelPadding)});
  auto pane = [&](ScrollView** view, std::unique_ptr<Flex> header) {
    header->setMinHeight(scaled(Style::controlHeightSm));
    auto scroll = ui::scrollView({
        .out = view,
        .contentScale = contentScale(),
        .scrollbarVisible = false,
        .viewportPaddingV = 0.0F,
        .flexGrow = 1.0F,
    });
    scroll->clearFill();
    scroll->clearBorder();
    scroll->content()->setAlign(FlexAlign::Stretch);
    rootLayout->addChild(
        ui::column({.align = FlexAlign::Stretch, .gap = gap, .flexGrow = 1.0F}, std::move(header), std::move(scroll))
    );
  };
  pane(
      &m_controls,
      ui::row(
          {.align = FlexAlign::Center, .gap = gap},
          ui::label({.text = i18n::tr("settings.widgets.names.workspace-layout"), .font = heading}),
          ui::label(
              {.out = &m_target,
               .font = {.size = scaled(Style::fontSizeCaption)},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .textAlign = TextAlign::End,
               .ellipsize = TextEllipsize::End,
               .flexGrow = 1.0F}
          )
      )
  );
  rootLayout->addChild(ui::separator({}));
  pane(
      &m_workspaces,
      ui::row(
          {.align = FlexAlign::Center, .gap = gap},
          ui::label({.text = i18n::tr("workspace-layout.workspaces"), .font = heading, .flexGrow = 1.0F}),
          ui::label(
              {.out = &m_count,
               .font = {.size = scaled(Style::fontSizeCaption)},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
          )
      )
  );
  m_workspaces->content()->setGap(scaled(Style::spaceXs));
  auto& content = *m_controls->content();
  content.setGap(gap);
  content.addChild(
      ui::label(
          {.out = &m_error,
           .text = i18n::tr("workspace-layout.failed"),
           .font = {.size = scaled(Style::fontSizeCaption)},
           .color = colorSpecFromRole(ColorRole::Error),
           .visible = false}
      )
  );
  addLayouts(content);
  addWindowControls(content);
  setRoot(std::move(rootLayout));
  root()->setAnimationManager(m_animations);
  sync();
}

void WorkspaceLayoutPanel::addLayouts(Flex& content) {
  const float gap = scaled(Style::spaceSm);
  const TextFont font{.size = scaled(Style::fontSizeCaption), .weight = FontWeight::Medium};
  Flex* row = nullptr;
  for (std::size_t i = 0; i < umbriel::layouts.size(); ++i) {
    if (i % 2 == 0) {
      content.addChild(ui::row({.out = &row, .gap = gap}));
    }
    const auto layout = umbriel::layouts[i];
    row->addChild(
        ui::button({
            .out = &m_layoutButtons[i],
            .text = workspace_layout::label(layout),
            .glyph = std::string(workspace_layout::glyph(layout)),
            .font = font,
            .glyphSize = scaled(Style::baseGlyphSize),
            .controlHeight = scaled(Style::controlHeight),
            .contentAlign = ButtonContentAlign::Start,
            .surfaceOpacity = panelCardOpacity(),
            .paddingH = scaled(Style::spaceMd),
            .gap = gap,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = contentScale(),
            .flexGrow = 1.0F,
            .onClick = [this, layout] { report(m_platform.setWorkspaceLayout(layout)); },
        })
    );
  }
  content.addChild(
      ui::row(
          {.out = &m_master, .align = FlexAlign::Center, .gap = gap},
          ui::label({.text = i18n::tr("workspace-layout.masters"), .font = font, .flexGrow = 1.0F}),
          iconButton(
              nullptr, "minus", i18n::tr("workspace-layout.fewer-masters"), contentScale(),
              [this] { report(m_platform.runLayoutAction(LayoutAction::FewerMasters)); }
          ),
          iconButton(nullptr, "plus", i18n::tr("workspace-layout.more-masters"), contentScale(), [this] {
            report(m_platform.runLayoutAction(LayoutAction::MoreMasters));
          })
      )
  );
  content.addChild(
      ui::button({
          .out = &m_centerColumn,
          .text = i18n::tr("workspace-layout.center-column"),
          .glyph = "focus-centered",
          .font = font,
          .glyphSize = scaled(Style::baseGlyphSize),
          .controlHeight = scaled(Style::controlHeightSm),
          .variant = ButtonVariant::Outline,
          .onClick = [this] { report(m_platform.runLayoutAction(LayoutAction::CenterColumn)); },
      })
  );
}

void WorkspaceLayoutPanel::addWindowControls(Flex& content) {
  const float gap = scaled(Style::spaceXs);
  const TextFont font{.size = scaled(Style::fontSizeCaption)};
  auto card = ui::column(
      {.align = FlexAlign::Stretch,
       .gap = gap,
       .padding = scaled(Style::spaceSm),
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
       .styleRadius = Style::radiusMd,
       .styleRadiusScale = contentScale()}
  );
  card->addChild(
      ui::label(
          {.out = &m_title,
           .font = {.size = scaled(Style::fontSizeBody), .weight = FontWeight::SemiBold},
           .ellipsize = TextEllipsize::End}
      )
  );
  card->addChild(
      ui::label(
          {.out = &m_details,
           .font = font,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .ellipsize = TextEllipsize::End}
      )
  );
  auto buttons = ui::row({.out = &m_windowControls, .gap = gap});
  auto add = [&](Button** button, const char* glyph, const char* key, LayoutAction command) {
    buttons->addChild(iconButton(button, glyph, i18n::tr(key), contentScale(), [this, command] {
      report(m_platform.runLayoutAction(command));
    }));
  };
  add(&m_float, "app-window", "workspace-layout.float", LayoutAction::ToggleFloating);
  add(&m_pin, "pin", "workspace-layout.pin", LayoutAction::TogglePinned);
  add(&m_center, "focus-centered", "workspace-layout.center-window", LayoutAction::CenterWindow);
  buttons->addChild(iconButton(&m_minimize, "minus", i18n::tr("workspace-layout.minimize"), contentScale(), [this] {
    if (const auto* window = m_platform.workspaceWindow()) {
      m_platform.minimizeWindow(window->windowId);
    }
  }));
  add(&m_maximize, "square", "workspace-layout.maximize", LayoutAction::ToggleMaximize);
  add(&m_fullscreen, "arrows-maximize", "workspace-layout.fullscreen", LayoutAction::ToggleFullscreen);
  for (const auto& button : buttons->children()) {
    button->setFlexGrow(1.0F);
  }
  card->addChild(std::move(buttons));

  auto extent = ui::row(
      {.out = &m_extent, .align = FlexAlign::Center, .gap = gap},
      ui::label({.text = i18n::tr("workspace-layout.extent"), .font = font, .flexGrow = 1.0F})
  );
  for (const auto& [label, fraction] : {std::pair{"⅓", 1.0 / 3}, {"½", 0.5}, {"⅔", 2.0 / 3}, {"1", 1.0}}) {
    extent->addChild(
        ui::button({
            .text = label,
            .font = TextFont{.size = scaled(Style::fontSizeBody)},
            .controlHeight = scaled(Style::controlHeightSm),
            .variant = ButtonVariant::Outline,
            .minWidth = scaled(Style::controlHeightLg),
            .paddingH = gap,
            .onClick = [this, fraction] { report(m_platform.setPrimaryExtent(fraction)); },
        })
    );
  }
  card->addChild(std::move(extent));
  content.addChild(std::move(card));
}

void WorkspaceLayoutPanel::sync() {
  const auto* workspace = m_platform.focusedWorkspace();
  const auto* output = m_platform.preferredInteractiveOutputInfo();
  m_target->setText(
      workspace && output ? output->connectorName + " · " + workspace->name : i18n::tr("workspace-layout.no-workspace")
  );
  const auto layout = workspace ? workspace->layout : std::nullopt;
  for (std::size_t i = 0; i < m_layoutButtons.size(); ++i) {
    m_layoutButtons[i]->setSelected(layout == umbriel::layouts[i]);
    m_layoutButtons[i]->setEnabled(workspace != nullptr);
  }
  const auto* window = m_platform.workspaceWindow();
  const bool column = layout == Layout::Scrolling && window && !window->floating;
  m_master->setVisible(layout == Layout::Master);
  m_centerColumn->setVisible(column);
  m_title->setText(
      window ? (window->title.empty() ? window->appId : window->title) : i18n::tr("workspace-layout.no-window")
  );
  m_details->setVisible(window != nullptr);
  m_windowControls->setVisible(window != nullptr);
  m_extent->setVisible(window && !window->fullscreen);
  if (window) {
    auto details = window->appId;
    if (window->width > 0 && window->height > 0) {
      if (!details.empty()) {
        details += " · ";
      }
      details += std::format("{} × {}", window->width, window->height);
    }
    m_details->setText(details);
    m_float->setEnabled(layout != Layout::Stacking && !window->pinned);
    m_float->setSelected(window->floating);
    m_pin->setSelected(window->pinned);
    m_pin->setEnabled(!window->fullscreen);
    m_center->setEnabled(window->floating && !window->fullscreen && !window->maximized);
    m_minimize->setEnabled(
        window->minimizeState && window->minimizeState->minimizable && !window->minimizeState->minimized
    );
    m_maximize->setGlyph(window->maximized ? "squares" : "square");
    m_fullscreen->setGlyph(window->fullscreen ? "arrows-minimize" : "arrows-maximize");
    m_maximize->setSelected(window->maximized);
    m_fullscreen->setSelected(window->fullscreen);
  }
  syncWorkspaces(window && !window->pinned, column);
}

void WorkspaceLayoutPanel::syncWorkspaces(bool canMove, bool canMoveColumn) {
  auto* list = m_workspaces->content();
  std::size_t index = 0;
  for (const auto& output : m_wayland.outputs()) {
    for (const auto& workspace : m_platform.workspaces(output.output)) {
      if (index == m_rows.size()) {
        auto& row = m_rows.emplace_back();
        list->addChild(
            ui::row(
                {.align = FlexAlign::Center, .gap = scaled(Style::spaceXs)},
                ui::button(
                    {.out = &row.activate,
                     .font = TextFont{.size = scaled(Style::fontSizeCaption)},
                     .glyphSize = scaled(Style::baseGlyphSize),
                     .controlHeight = scaled(Style::controlHeightSm),
                     .contentAlign = ButtonContentAlign::Start,
                     .variant = ButtonVariant::Ghost,
                     .paddingH = scaled(Style::spaceSm),
                     .flexGrow = 1.0F}
                ),
                iconButton(&row.move, "arrow-move-right", i18n::tr("workspace-layout.move-window"), contentScale(), {}),
                iconButton(
                    &row.moveColumn, "column-insert-right", i18n::tr("workspace-layout.move-column"), contentScale(), {}
                )
            )
        );
        row.activate->setOnClick([this, index] {
          const auto& target = m_rows[index];
          report(m_platform.activateWorkspace(target.output, target.workspace));
        });
        auto move = [this, index](WorkspaceMove type) {
          const auto& target = m_rows[index];
          report(m_platform.moveToWorkspace(target.output, target.workspace, type));
        };
        row.move->setOnClick([move] { move(WorkspaceMove::Window); });
        row.moveColumn->setOnClick([move] { move(WorkspaceMove::Column); });
      }
      auto& row = m_rows[index++];
      row.move->setVisible(canMove && !workspace.focused);
      row.moveColumn->setVisible(canMoveColumn && !workspace.focused);
      if (workspace.focused && (!row.workspace.focused || row.workspace.id != workspace.id)) {
        m_workspaces->requestScrollIntoView(row.activate);
      }
      row.output = output.output;
      row.workspace = workspace;
      auto title = m_wayland.outputs().size() > 1 ? output.connectorName + " · " : std::string{};
      title += workspace.name;
      if (workspace.layout) {
        title += " · " + workspace_layout::label(*workspace.layout);
      }
      row.activate->setText(title);
      if (m_wayland.outputs().size() > 1 || workspace.named) {
        row.activate->setTooltip(title);
      } else {
        row.activate->setTooltip({});
      }
      row.activate->setGlyph(workspace.layout ? workspace_layout::glyph(*workspace.layout) : "layout-columns");
      row.activate->setSelected(workspace.focused);
    }
  }
  m_count->setText(std::to_string(index));
  while (m_rows.size() > index) {
    list->removeChild(list->children().back().get());
    m_rows.pop_back();
  }
}

void WorkspaceLayoutPanel::report(bool ok) {
  m_error->setVisible(!ok);
  PanelManager::instance().refreshPanel("workspace-layout");
}

void WorkspaceLayoutPanel::doUpdate(Renderer&) { sync(); }

void WorkspaceLayoutPanel::doLayout(Renderer& renderer, float width, float height) {
  const bool split = width >= scaled(kSplitWidth);
  m_rootLayout->setDirection(split ? FlexDirection::Horizontal : FlexDirection::Vertical);
  m_controls->parent()->setFlexGrow(split ? 1.15F : 1.65F);
  if (split) {
    height = std::min(height, scaled(kWideHeight - 2 * Style::panelPadding));
  }
  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);
}

float WorkspaceLayoutPanel::measureContentHeight(Renderer&, float width) {
  if (width < scaled(kSplitWidth)) {
    return preferredHeight();
  }
  const auto naturalHeight = [this](const ScrollView* scroll) {
    return m_rootLayout->height() - scroll->contentViewportHeight() + scroll->content()->height();
  };
  return std::min(
      scaled(kWideHeight - 2 * Style::panelPadding), std::max(naturalHeight(m_controls), naturalHeight(m_workspaces))
  );
}

void WorkspaceLayoutPanel::scrollFocusedInputIntoView(InputArea* area) {
  if (auto* view = findEnclosingScrollView(area)) {
    scrollNodeIntoScrollView(*view, nullptr, *area, 0.0F);
  }
}
