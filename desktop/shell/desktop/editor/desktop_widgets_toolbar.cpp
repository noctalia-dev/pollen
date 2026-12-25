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
  constexpr float kToolbarY = 68.0F;
  constexpr float kContentWidth = 440.0F;
  constexpr float kControl = Style::controlHeightSm;
} // namespace

void DesktopWidgetsEditor::OverlaySurface::buildToolbar(DesktopWidgetsEditor& editor) {
  const float width = std::min(kContentWidth + 2 * Style::spaceMd, sceneRoot->width());
  const float contentWidth = std::max(1.0F, width - 2 * Style::spaceMd);
  auto panel = ui::column({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceSm,
      .paddingV = Style::spaceSm,
      .paddingH = Style::spaceMd,
      .fill = colorSpecFromRole(ColorRole::Surface, 0.96F),
      .styleRadius = Style::radiusXl,
      .border = colorSpecFromRole(ColorRole::OutlineVariant),
      .width = width,
  });
  const ui::FlexProps row{
      .align = FlexAlign::Center,
      .justify = FlexJustify::Center,
      .wrap = true,
      .gap = Style::spaceXs,
      .width = contentWidth
  };
  InputArea* grip = nullptr;
  auto title = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceXs, .paddingH = Style::spaceXs, .minHeight = kControl},
      ui::glyph({.glyph = "menu-2", .glyphSize = 14.0F}),
      ui::label(
          {.text = i18n::tr("desktop-widgets.editor.title"),
           .font = {.size = Style::fontSizeBody, .weight = FontWeight::Bold}}
      ),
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
  );
  const auto* titleNode = title.get();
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
  panel->addChild(
      ui::row(
          row, std::move(title),
          ui::button({
              .text = i18n::tr("desktop-widgets.editor.state.grid"),
              .controlHeight = kControl,
              .selected = editor.m_snapshot.grid.visible,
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
              .width = 76.0F,
              .onSelectionChanged =
                  [&editor, sizes = std::move(sizes)](std::size_t i, std::string_view) {
                    editor.m_snapshot.grid.cellSize = sizes.at(i);
                    editor.requestLayout();
                  },
          }),
          ui::button(
              {.text = i18n::tr(
                   editor.m_saveError ? "desktop-widgets.editor.actions.retry" : "desktop-widgets.editor.actions.done"
               ),
               .controlHeight = kControl,
               .variant = ButtonVariant::Primary,
               .onClick = [&editor] { editor.requestExit(); }}
          )
      )
  );

  if (editor.m_saveError) {
    panel->addChild(
        ui::row(
            row,
            ui::label(
                {.text = i18n::tr("desktop-widgets.editor.save-failed"), .color = colorSpecFromRole(ColorRole::Error)}
            ),
            ui::button(
                {.text = i18n::tr("desktop-widgets.editor.actions.discard"),
                 .controlHeight = kControl,
                 .variant = ButtonVariant::Destructive,
                 .onClick = [&editor] { editor.requestExit(true); }}
            )
        )
    );
    panel->addChild(
        ui::label(
            {.text = *editor.m_saveError,
             .maxWidth = contentWidth,
             .maxLines = 4,
             .configure = [error = *editor.m_saveError](Label& label) { label.setTooltip(error); }}
        )
    );
  }
  editor.buildProfileControls(*this, *panel);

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
  panel->addChild(
      ui::row(
          row,
          ui::select({
              .options = std::move(names),
              .selectedIndex = selectedType,
              .controlHeight = kControl,
              .width = std::min(280.0F, contentWidth),
              .onSelectionChanged = [this, types = std::move(types)](
                                        std::size_t i, std::string_view
                                    ) { addWidgetType = types.at(i).value; },
          }),
          ui::button({
              .text = i18n::tr("desktop-widgets.editor.actions.add"),
              .glyph = "plus",
              .controlHeight = kControl,
              .enabled = canAdd,
              .variant = ButtonVariant::Secondary,
              .onClick = [this, &editor] { editor.addWidget(outputName, addWidgetType); },
          })
      )
  );

  const auto& widgets = editor.m_snapshot.widgets();
  const auto selected = std::ranges::find(widgets, editor.m_selectedWidgetId, &DesktopWidgetState::id);
  if (selected != widgets.end()) {
    auto actions = ui::row(row);
    const auto action = [&](const char* glyph, const char* tooltip, std::function<void()> callback, bool enabled = true,
                            bool active = false, ButtonVariant variant = ButtonVariant::Default) {
      actions->addChild(
          ui::button(
              {.glyph = glyph,
               .controlHeight = kControl,
               .enabled = enabled,
               .selected = active,
               .variant = variant,
               .tooltip = i18n::tr(tooltip),
               .width = kControl,
               .onClick = std::move(callback)}
          )
      );
    };
    action("copy-plus", "desktop-widgets.editor.actions.clone", [&editor] { editor.cloneSelectedWidgets(); });
    action(
        "stack-back", "desktop-widgets.editor.actions.stack-back", [&editor] { editor.reorderSelectedWidget(false); },
        selected != widgets.begin()
    );
    action(
        "stack-front", "desktop-widgets.editor.actions.stack-front", [&editor] { editor.reorderSelectedWidget(true); },
        std::next(selected) != widgets.end()
    );
    action(
        "flip-vertical", "desktop-widgets.editor.actions.flip-horizontal",
        [&editor] { editor.flipSelectedWidgets(true); }, true, selected->flipX
    );
    action(
        "flip-horizontal", "desktop-widgets.editor.actions.flip-vertical",
        [&editor] { editor.flipSelectedWidgets(false); }, true, selected->flipY
    );
    action(
        "settings", "desktop-widgets.editor.actions.settings",
        [&editor] {
          editor.m_inspectorOpen = !editor.m_inspectorOpen;
          editor.requestLayout();
        },
        true, editor.m_inspectorOpen
    );
    action(
        selected->enabled ? "eye" : "eye-off",
        selected->enabled ? "desktop-widgets.editor.actions.hide" : "desktop-widgets.editor.actions.show",
        [&editor] { editor.toggleSelectedWidgetEnabled(); }, true, selected->enabled
    );
    if (editor.fileWidget(selected->id)) {
      action("refresh", "desktop-widgets.editor.actions.reset", [&editor] { editor.resetSelectedWidget(); });
    } else {
      action(
          "trash", "desktop-widgets.editor.actions.trash", [&editor] { editor.removeSelectedWidget(); }, true, false,
          ButtonVariant::Destructive
      );
    }
    panel->addChild(std::move(actions));
  }

  auto& renderer = surface->renderTarget().renderer();
  panel->layout(renderer);
  grip->setFrameSize(titleNode->width(), titleNode->height());
  const float height = std::min(panel->height(), sceneRoot->height());
  auto wrapper = ui::inputArea({.frameWidth = width, .frameHeight = height, .zIndex = 200});
  if (panel->height() > height) {
    auto scroll = ui::scrollView({.viewportPaddingV = 0.0F, .width = width, .height = height});
    scroll->content()->addChild(std::move(panel));
    wrapper->addChild(std::move(scroll));
  } else {
    wrapper->addChild(std::move(panel));
  }
  toolbar = sceneRoot->addChild(std::move(wrapper));
  if (!toolbarMoved) {
    toolbarX = std::round((sceneRoot->width() - width) * 0.5F);
    toolbarY = kToolbarY;
  }
  editor.clampToolbarPosition(*this, width, height);
  toolbar->setPosition(toolbarX, toolbarY);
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
  if (widget.type == "button") {
    widget.settings.emplace("glyph", std::string("heart"));
  } else if (widget.type == "sysmon") {
    widget.settings.emplace("stat2", std::string("cpu_temp"));
  } else if (widget.type == "sticker") {
    openFileChooser(
        {.title = i18n::tr("desktop-widgets.editor.dialogs.select-sticker-image"),
         .extensions = DirectoryScanner::imageExtensionFilter(true)},
        [this, widget = std::move(widget)](FileChooser::Result result) mutable {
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

const DesktopWidgetState* DesktopWidgetsEditor::fileWidget(const std::string& id) const {
  const auto profile = m_base.profiles.find(m_snapshot.activeProfile);
  if (profile == m_base.profiles.end()) {
    return nullptr;
  }
  const auto it = std::ranges::find(profile->second.widgets, id, &DesktopWidgetState::id);
  return it == profile->second.widgets.end() ? nullptr : &*it;
}

void DesktopWidgetsEditor::removeSelectedWidget() {
  auto& widgets = m_snapshot.widgets();
  const auto count = std::erase_if(widgets, [this](const auto& widget) {
    return isWidgetSelected(widget.id) && !fileWidget(widget.id);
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
  if (const auto* original = fileWidget(m_selectedWidgetId)) {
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
