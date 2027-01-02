#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "system/directory_scanner.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace {
  constexpr float kControl = Style::controlHeightSm;
} // namespace

void DesktopWidgetsEditor::OverlaySurface::setToolbarMenu(ToolbarMenu menu) {
  toolbarMenu = menu;
  sceneRebuildRequested = true;
  surface->requestLayout();
}

void DesktopWidgetsEditor::OverlaySurface::buildToolbar(DesktopWidgetsEditor& editor) {
  const float available = sceneRoot->width();
  const bool compact = available < 980;
  const bool tiny = available < 720;
  const bool more = toolbarMenu == ToolbarMenu::More;
  const bool profiles = !more && toolbarMenu != ToolbarMenu::Closed;
  const float menuWidth = std::min(380.0F, available);
  const ui::FlexProps row{.align = FlexAlign::Center, .gap = Style::spaceXs};
  auto panel = ui::column({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd,
      .padding = Style::spaceMd,
      .fill = colorSpecFromRole(ColorRole::Surface, 0.96F),
      .styleRadius = Style::radiusXl,
      .border = colorSpecFromRole(ColorRole::OutlineVariant),
  });
  const ui::FlexProps groups{.align = FlexAlign::Center, .gap = tiny ? Style::spaceXs : Style::spaceMd};
  auto* header = panel->addChild(ui::row(groups));
  auto* tools = header;
  InputArea* grip = nullptr;
  auto* handle = header->addChild(
      ui::row(
          {.align = FlexAlign::Center, .paddingH = Style::spaceXs, .minHeight = kControl},
          ui::glyph({.glyph = "grip-vertical", .glyphSize = 16.0F}),
          ui::inputArea({
              .out = &grip,
              .cursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE,
              .zIndex = 1,
              .participatesInLayout = false,
              .onPress = [this, &editor](const InputArea::PointerData& data) {
                if (data.pressed) {
                  editor.startToolbarDrag(outputName);
                }
              },
          })
      )
  );
  Button* profileButton = nullptr;
  Button* moreButton = nullptr;
  std::unique_ptr<Flex> menu;
  std::vector<ui::SegmentedOption> options;
  std::vector<Mode> modes;
  const auto addMode = [&](Mode mode, const char* key, const char* icon) {
    const auto title = i18n::tr(key);
    modes.push_back(mode);
    options.push_back({.label = tiny ? "" : title, .glyph = tiny ? icon : "", .tooltip = title});
  };
  if (editor.m_original.enabled) {
    addMode(Mode::Desktop, "desktop-widgets.editor.desktop", "device-desktop");
  }
  addMode(Mode::Bars, "desktop-widgets.editor.bars", "layout-navbar");
  addMode(Mode::ControlCenter, "desktop-widgets.editor.control-center", "adjustments-horizontal");
  header->addChild(
      ui::segmented({
          .options = std::move(options),
          .selectedIndex = static_cast<std::size_t>(std::ranges::find(modes, editor.m_mode) - modes.begin()),
          .compact = true,
          .height = kControl,
          .onChange = [&editor, modes = std::move(modes)](std::size_t i) { editor.setMode(modes.at(i)); },
      })
  );
  if (editor.m_mode != Mode::Desktop) {
    panel->layout(surface->renderTarget().renderer());
    const float room = available - panel->width() - 2.F * (tiny ? kControl : 84.F) - 3.F * Style::spaceMd;
    if (room > 0.F) {
      header->addChild(
          ui::label(
              {.text = i18n::tr(editor.m_mode == Mode::Bars ? "bar-editor.hint" : "control-center.editor.hint"),
               .maxWidth = room,
               .maxLines = 4}
          )
      );
    }
  } else {
    if (!compact) {
      tools = panel->addChild(ui::row(groups));
    }
    const auto layout = i18n::tr("desktop-widgets.editor.profiles.label");
    if (!compact) {
      header->addChild(ui::label({.text = layout}));
    }
    header->addChild(
        ui::button({
            .out = &profileButton,
            .text = tiny ? std::nullopt : std::optional(editor.m_snapshot.activeProfile),
            .glyph = "chevron-down",
            .controlHeight = kControl,
            .selected = profiles,
            .tooltip = layout + ": " + editor.m_snapshot.activeProfile,
            .maxWidth = compact ? 112.0F : 128.0F,
            .paddingH = Style::spaceSm,
            .onClick = [this] { setToolbarMenu(ToolbarMenu::Profiles); },
        })
    );
    if (profiles || more) {
      menu = ui::column(
          {.align = FlexAlign::Stretch,
           .gap = Style::spaceSm,
           .padding = Style::spaceMd,
           .fill = colorSpecFromRole(ColorRole::Surface),
           .styleRadius = Style::radiusLg,
           .border = colorSpecFromRole(ColorRole::OutlineVariant),
           .width = menuWidth}
      );
      if (profiles) {
        editor.buildProfileControls(*this, *menu);
      } else {
        editor.buildWidgetChooser(*this, *menu);
      }
    }

    const auto buildGrid = [&editor, row] {
      std::vector<std::int32_t> sizes{8, 16, 24, 32, 64};
      const auto cellSize = editor.m_snapshot.grid.cellSize;
      if (!std::ranges::contains(sizes, cellSize)) {
        sizes.insert(std::ranges::lower_bound(sizes, cellSize), cellSize);
      }
      std::vector<std::string> labels;
      labels.reserve(sizes.size());
      for (auto value : sizes) {
        labels.push_back(std::to_string(value));
      }
      const auto index = static_cast<std::size_t>(std::ranges::find(sizes, cellSize) - sizes.begin());
      return ui::row(
          row,
          ui::button({
              .text = i18n::tr("desktop-widgets.editor.state.grid"),
              .controlHeight = kControl,
              .selected = editor.m_snapshot.grid.visible,
              .maxWidth = 84.0F,
              .onClick =
                  [&editor] {
                    editor.m_snapshot.grid.visible = !editor.m_snapshot.grid.visible;
                    editor.requestLayout();
                  },
          }),
          ui::select({
              .options = std::move(labels),
              .selectedIndex = index,
              .controlHeight = kControl,
              .horizontalPadding = Style::spaceSm,
              .width = 80.0F,
              .onSelectionChanged = [&editor, sizes = std::move(sizes)](std::size_t i, std::string_view) {
                editor.m_snapshot.grid.cellSize = sizes.at(i);
                editor.requestLayout();
              },
          })
      );
    };

    if (!compact || more) {
      auto types = desktop_settings::desktopWidgetTypeOptions();
      std::vector<std::string> names;
      names.reserve(types.size());
      std::size_t selectedType = 0;
      for (auto& type : types) {
        if (type.value == addWidgetType) {
          selectedType = names.size();
        }
        names.push_back(std::move(type.label));
      }
      addWidgetType = types.at(selectedType).value;
      const auto* current = editor.m_wayland->outputs().find(output);
      const bool canAdd = current && !desktop_widgets::outputBinding(editor.m_wayland->outputs(), *current).empty();
      auto& target = compact ? *menu : *tools;
      target.addChild(
          ui::row(
              row,
              ui::select({
                  .options = std::move(names),
                  .selectedIndex = selectedType,
                  .controlHeight = kControl,
                  .horizontalPadding = Style::spaceSm,
                  .width = std::min(compact ? 144.0F : 176.0F, available - 72.0F),
                  .onSelectionChanged = [this, types = std::move(types)](
                                            std::size_t i, std::string_view
                                        ) { addWidgetType = types.at(i).value; },
              }),
              ui::button({
                  .glyph = "plus",
                  .controlHeight = kControl,
                  .enabled = canAdd,
                  .variant = ButtonVariant::Primary,
                  .tooltip = i18n::tr("desktop-widgets.editor.actions.add"),
                  .onClick = [this, &editor] {
                    toolbarMenu = ToolbarMenu::Closed;
                    editor.addWidget(outputName, addWidgetType);
                  },
              })
          )
      );
      const auto& widgets = editor.m_snapshot.widgets();
      const auto selected = std::ranges::find(widgets, editor.m_selectedWidgetId, &DesktopWidgetState::id);
      const bool hasSelection = selected != widgets.end();
      auto actions =
          ui::row({.align = FlexAlign::Center, .wrap = compact, .gap = Style::spaceXs, .fillWidth = compact});
      const auto action = [&](const char* glyph, const char* tooltip, std::function<void()> callback,
                              bool enabled = true, bool active = false,
                              ButtonVariant variant = ButtonVariant::Default) {
        actions->addChild(
            ui::button(
                {.glyph = glyph,
                 .controlHeight = kControl,
                 .enabled = hasSelection && enabled,
                 .selected = active,
                 .variant = variant,
                 .tooltip = i18n::tr(tooltip),
                 .width = kControl,
                 .onClick = [this, callback = std::move(callback)] {
                   toolbarMenu = ToolbarMenu::Closed;
                   callback();
                 }}
            )
        );
      };
      action("copy-plus", "desktop-widgets.editor.actions.clone", [&editor] { editor.cloneSelectedWidgets(); });
      action(
          "stack-back", "desktop-widgets.editor.actions.stack-back", [&editor] { editor.reorderSelectedWidget(false); },
          selected != widgets.begin()
      );
      action(
          "stack-front", "desktop-widgets.editor.actions.stack-front",
          [&editor] { editor.reorderSelectedWidget(true); }, hasSelection && std::next(selected) != widgets.end()
      );
      action(
          "flip-vertical", "desktop-widgets.editor.actions.flip-horizontal",
          [&editor] { editor.flipSelectedWidgets(true); }, true, hasSelection && selected->flipX
      );
      action(
          "flip-horizontal", "desktop-widgets.editor.actions.flip-vertical",
          [&editor] { editor.flipSelectedWidgets(false); }, true, hasSelection && selected->flipY
      );
      action(
          "settings", "desktop-widgets.editor.actions.settings",
          [&editor] {
            editor.m_inspectorOpen = !editor.m_inspectorOpen;
            editor.requestLayout();
          },
          true, hasSelection && editor.m_inspectorOpen
      );
      action(
          !hasSelection || selected->enabled ? "eye" : "eye-off",
          !hasSelection || selected->enabled ? "desktop-widgets.editor.actions.hide"
                                             : "desktop-widgets.editor.actions.show",
          [&editor] { editor.toggleSelectedWidgetEnabled(); }, true, hasSelection && selected->enabled
      );
      if (hasSelection && editor.fileWidget(editor.m_snapshot.activeProfile, selected->id)) {
        action("refresh", "desktop-widgets.editor.actions.reset", [&editor] { editor.resetSelectedWidget(); });
      } else {
        action(
            "trash", "desktop-widgets.editor.actions.trash", [&editor] { editor.removeSelectedWidget(); }, true, false,
            ButtonVariant::Destructive
        );
      }
      target.addChild(std::move(actions));
      if (!compact) {
        target.addChild(
            ui::separator(
                {.orientation = SeparatorOrientation::VerticalRule, .width = Style::borderWidth, .height = kControl}
            )
        );
      }
      target.addChild(buildGrid());
    }

    tools->addChild(
        ui::button(
            {.out = &moreButton,
             .glyph = "dots",
             .controlHeight = kControl,
             .selected = more,
             .tooltip = i18n::tr("desktop-widgets.editor.actions.more"),
             .onClick = [this] { setToolbarMenu(ToolbarMenu::More); }}
        )
    );
  }
  if (header != tools) {
    header->addChild(ui::spacer());
  }
  const auto cancel = i18n::tr("desktop-widgets.editor.actions.cancel");
  header->addChild(
      ui::button({
          .text = tiny ? std::nullopt : std::optional(cancel),
          .glyph = tiny ? std::optional<std::string>("x") : std::nullopt,
          .controlHeight = kControl,
          .tooltip = i18n::tr("desktop-widgets.editor.actions.discard"),
          .maxWidth = 84.F,
          .onClick = [&editor] { editor.requestExit(true); },
      })
  );
  const auto done =
      i18n::tr(editor.m_saveError ? "desktop-widgets.editor.actions.retry" : "desktop-widgets.editor.actions.done");
  header->addChild(
      ui::button(
          {.text = tiny ? std::nullopt : std::optional(done),
           .glyph = tiny ? std::optional<std::string>(editor.m_saveError ? "refresh" : "check") : std::nullopt,
           .controlHeight = kControl,
           .variant = ButtonVariant::Primary,
           .tooltip = done,
           .maxWidth = 84.0F,
           .onClick = [&editor] { editor.requestExit(); }}
      )
  );

  auto& renderer = surface->renderTarget().renderer();
  panel->layout(renderer);
  grip->setFrameSize(handle->width(), handle->height());
  const float width = panel->width();
  const float height = panel->height();
  auto wrapper = ui::inputArea({.frameWidth = width, .frameHeight = height, .zIndex = 200});
  wrapper->addChild(std::move(panel));
  toolbar = sceneRoot->addChild(std::move(wrapper));
  if (!toolbarMoved) {
    toolbarX = std::round((sceneRoot->width() - width) * 0.5F);
    toolbarY = kEdgeClearance;
  }
  if (editor.m_mode == Mode::Bars) {
    buildBarLabels(editor);
  }
  editor.clampToolbarPosition(*this, width, height);
  toolbar->setPosition(toolbarX, toolbarY);

  if (!menu && !editor.m_saveError) {
    return;
  }
  if (menu) {
    sceneRoot->addChild(
        ui::inputArea(
            {.frameWidth = available,
             .frameHeight = sceneRoot->height(),
             .zIndex = 202,
             .onClick = [this](const auto&) { setToolbarMenu(ToolbarMenu::Closed); }}
        )
    );
  } else {
    menu = ui::column(
        {.align = FlexAlign::Stretch,
         .gap = Style::spaceSm,
         .padding = Style::spaceMd,
         .fill = colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusLg,
         .border = colorSpecFromRole(ColorRole::Error),
         .width = menuWidth},
        ui::label(
            {.text = i18n::tr("desktop-widgets.editor.save-failed"), .color = colorSpecFromRole(ColorRole::Error)}
        ),
        ui::label(
            {.text = editor.m_saveError,
             .maxWidth = menuWidth - 2 * Style::spaceMd,
             .maxLines = 4,
             .configure = [error = *editor.m_saveError](Label& label) { label.setTooltip(error); }}
        )
    );
  }
  menu->layout(renderer);
  const float below = toolbarY + height + Style::spaceXs;
  const float above = toolbarY - Style::spaceXs;
  const float room = sceneRoot->height() - below;
  const float menuHeight = std::min(menu->height(), std::max({1.0F, above, room}));
  const float x = profiles ? header->x() + profileButton->x()
                           : (more ? tools->x() + moreButton->x() + moreButton->width() : width) - menuWidth;
  auto popup = ui::inputArea(
      {.x = std::clamp(toolbarX + x, 0.0F, available - menuWidth),
       .y = room >= menuHeight ? below : above - menuHeight,
       .frameWidth = menuWidth,
       .frameHeight = menuHeight,
       .zIndex = 203}
  );
  if (menu->height() > menuHeight) {
    auto scroll = ui::scrollView({.viewportPaddingV = 0.0F, .width = menuWidth, .height = menuHeight});
    scroll->content()->addChild(std::move(menu));
    popup->addChild(std::move(scroll));
  } else {
    popup->addChild(std::move(menu));
  }
  sceneRoot->addChild(std::move(popup));
}

std::string DesktopWidgetsEditor::nextWidgetId() const {
  for (auto number = m_snapshot.widgets().size() + 1;; ++number) {
    auto id = std::format("desktop-widget-{:016x}", number);
    if (!findWidgetState(id)) {
      return id;
    }
  }
}

void DesktopWidgetsEditor::addWidget(const std::string& outputName, const std::string& type) {
  const auto* output = desktop_widgets::findOutputByKey(*m_wayland, outputName);
  if (!output) {
    return;
  }
  DesktopWidgetState widget;
  widget.id = nextWidgetId();
  widget.type = type;
  widget.outputName = desktop_widgets::outputBinding(m_wayland->outputs(), *output);
  if (widget.outputName.empty()) {
    return;
  }
  if (widget.type == "sysmon") {
    widget.settings.emplace("stat2", std::string("cpu_temp"));
  } else if (widget.type == "sticker") {
    openFileChooser(
        {.title = i18n::tr("desktop-widgets.editor.dialogs.select-sticker-image"),
         .extensions = DirectoryScanner::imageExtensionFilter(true)},
        [this, widget = std::move(widget)](const FileChooser::Result& result) mutable {
          if (result.status == FileChooser::Status::Selected) {
            widget.settings["image_path"] = result.path.string();
            if (const auto* current = desktop_widgets::resolveStateOutput(*m_wayland, widget)) {
              desktop_widgets::ensureCanvas(m_snapshot.profile(), widget, *current);
            }
            setSingleSelection(widget.id);
            m_snapshot.widgets().push_back(std::move(widget));
            requestLayout();
          }
        }
    );
    return;
  }
  desktop_widgets::ensureCanvas(m_snapshot.profile(), widget, *output);
  setSingleSelection(widget.id);
  m_snapshot.widgets().push_back(std::move(widget));
  requestLayout();
}

const DesktopWidgetState* DesktopWidgetsEditor::fileWidget(const std::string& name, const std::string& id) const {
  const auto profile = m_base.profiles.find(name);
  if (profile == m_base.profiles.end()) {
    return nullptr;
  }
  const auto it = std::ranges::find(profile->second.widgets, id, &DesktopWidgetState::id);
  return it == profile->second.widgets.end() ? nullptr : &*it;
}

void DesktopWidgetsEditor::removeSelectedWidget() {
  auto& widgets = m_snapshot.widgets();
  const auto count = std::erase_if(widgets, [this](const auto& widget) {
    return isWidgetSelected(widget.id) && !fileWidget(m_snapshot.activeProfile, widget.id);
  });
  if (count > 0) {
    const auto original = m_original.profiles.find(m_snapshot.activeProfile);
    if (original != m_original.profiles.end()) {
      std::erase_if(m_snapshot.profile().canvases, [&](const auto& entry) {
        return !original->second.canvases.contains(entry.first)
            && std::ranges::none_of(widgets, [&](const auto& widget) {
                 return desktop_widgets::findCanvas(m_snapshot.profile(), widget.outputName) == &entry.second;
               });
      });
    }
    clearSelection();
    requestLayout();
  }
}

void DesktopWidgetsEditor::resetSelectedWidget() {
  if (const auto* original = fileWidget(m_snapshot.activeProfile, m_selectedWidgetId)) {
    if (auto* state = findWidgetState(m_selectedWidgetId)) {
      *state = *original;
      requestLayout();
    }
  }
}

void DesktopWidgetsEditor::toggleSelectedWidgetEnabled() {
  if (auto* state = findWidgetState(m_selectedWidgetId)) {
    state->enabled = !state->enabled;
    requestLayout();
  }
}

void DesktopWidgetsEditor::reorderSelectedWidget(bool front) {
  auto& widgets = m_snapshot.widgets();
  const auto it = std::ranges::find(widgets, m_selectedWidgetId, &DesktopWidgetState::id);
  if (it == widgets.end()) {
    return;
  }
  if (front) {
    std::rotate(it, std::next(it), widgets.end());
  } else {
    std::rotate(widgets.begin(), it, std::next(it));
  }
  requestLayout();
}

void DesktopWidgetsEditor::flipSelectedWidgets(bool horizontal) {
  for (auto& widget : m_snapshot.widgets()) {
    if (isWidgetSelected(widget.id)) {
      bool& flip = horizontal ? widget.flipX : widget.flipY;
      flip = !flip;
    }
  }
  requestLayout();
}

float DesktopWidgetsEditor::duplicateOffset() const {
  return shouldSnap() ? static_cast<float>(m_snapshot.grid.cellSize) : 24.0F;
}

std::vector<DesktopWidgetsEditor::WidgetCopy> DesktopWidgetsEditor::selectedWidgetTemplates() {
  std::vector<WidgetCopy> copies;
  copies.reserve(m_selectedWidgetIds.size());
  for (const auto& widget : m_snapshot.widgets()) {
    if (isWidgetSelected(widget.id)) {
      const auto* view = findView(widget.id);
      copies.push_back(
          {widget, view ? view->intrinsicWidth / view->canvasScale : widget.boxWidth,
           view ? view->intrinsicHeight / view->canvasScale : widget.boxHeight}
      );
    }
  }
  return copies;
}

void DesktopWidgetsEditor::insertWidgetCopies(
    std::vector<WidgetCopy> templates, float offset, const WaylandOutput* target
) {
  if (templates.empty()) {
    return;
  }
  clearSelection();
  for (auto& entry : templates) {
    auto& copy = entry.state;
    copy.id = nextWidgetId();
    const auto* output = target ? target : desktop_widgets::resolveStateOutput(*m_wayland, copy);
    if (output && desktop_widgets::usableOutput(*output)) {
      if (target) {
        auto binding = desktop_widgets::outputBinding(m_wayland->outputs(), *output);
        if (binding.empty()) {
          continue;
        }
        copy.outputName = std::move(binding);
      }
      desktop_widgets::ensureCanvas(m_snapshot.profile(), copy, *output);
      if (entry.width > 0 && entry.height > 0) {
        const float scale = desktop_widgets::canvasScale(m_snapshot.profile(), copy, *output);
        const float width = entry.width * scale;
        const float height = entry.height * scale;
        const auto center = desktop_widgets::resolvePlacement(copy, *output, width, height, scale);
        desktop_widgets::placeWidget(
            copy, *output, width, height, center.cx + offset, center.cy + offset, false, true, true, scale
        );
      }
    }
    m_selectedWidgetIds.insert(copy.id);
    m_selectedWidgetId = copy.id;
    m_snapshot.widgets().push_back(std::move(copy));
  }
  requestLayout();
}

void DesktopWidgetsEditor::cloneSelectedWidgets() {
  insertWidgetCopies(selectedWidgetTemplates(), duplicateOffset(), nullptr);
}

void DesktopWidgetsEditor::copySelectedWidgets() {
  m_widgetClipboard = selectedWidgetTemplates();
  m_pasteCount = 0;
}

void DesktopWidgetsEditor::pasteWidgets() {
  ++m_pasteCount;
  insertWidgetCopies(
      m_widgetClipboard, duplicateOffset() * static_cast<float>(m_pasteCount), m_wayland->outputs().find(m_activeOutput)
  );
}
